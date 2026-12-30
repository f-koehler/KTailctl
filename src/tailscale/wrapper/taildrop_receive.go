package main

// #include <stdint.h>
// typedef void (*tailscale_taildrop_progress_callback)(void *userdata, int64_t bytes_sent);
// extern void tailscale_bridge_taildrop_progress_callback(tailscale_taildrop_progress_callback cb, void *userdata, int64_t bytes_sent);
import "C"

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"os"
	"sync"
	"syscall"
	"time"
	"unsafe"

	"tailscale.com/client/local"
	"tailscale.com/client/tailscale/apitype"
	"tailscale.com/ipn"
	"tailscale.com/util/quarantine"
)

// The Go end of receiving files via Taildrop. Files that arrive wait in an inbox of tailscaled until they are moved out of it, which "tailscale file get"
// does for the command line. The loop that does it for KTailctl, and everything about where files end up, is on the C++ side. This is what it needs from Go:
// look into the inbox, copy a file out of it and delete it from there.
//
// All three return a JSON object that is parsed on the C++ side:
//
//	{"files": [{"name": "a.txt", "size": 12}], "error": "", "kind": ""}
//
// "files" only exists for the files of the inbox, and is absent if it is empty. With it comes "profile", the login profile whose inbox that is. If "error" is not empty, the call failed, and "kind" is one of:
//
//	cancelled     The job was cancelled with tailscaleTaildropCancel.
//	accessDenied  The user may not use the inbox. Trying again is pointless until that changes, for example by the user becoming the operator.
//	other         Everything else, like tailscaled not running or Taildrop being disabled. This may change by itself.
//
// The calls that take a job ID are cancelled by tailscaleTaildropCancel like a transfer of tailscaleTaildropSendFile, and share its ID space, so an ID must
// be unique among all of them. The ID of a cancelled job stays cancelled until tailscaleTaildropRelease is called.

// Inbox is the part of the LocalAPI client used for receiving files
type Inbox interface {
	AwaitWaitingFiles(ctx context.Context, d time.Duration) ([]apitype.WaitingFile, error)
	GetWaitingFile(ctx context.Context, baseName string) (rc io.ReadCloser, size int64, err error)
	DeleteWaitingFile(ctx context.Context, baseName string) error
	ProfileStatus(ctx context.Context) (current ipn.LoginProfile, all []ipn.LoginProfile, err error)
}

var _ Inbox = (*local.Client)(nil)

const (
	errorKindCancelled    = "cancelled"
	errorKindAccessDenied = "accessDenied"
	errorKindOther        = "other"
)

type InboxFile struct {
	Name string `json:"name"`
	Size int64  `json:"size"`
}

type InboxResult struct {
	Files   []InboxFile   `json:"files,omitempty"`
	Profile ipn.ProfileID `json:"profile,omitempty"`
	Error   string        `json:"error"`
	Kind    string        `json:"kind"`
}

// profileMutex keeps KTailctl from switching the profile between the check and the delete in deleteFile.
var profileMutex sync.Mutex

const errNoFile = "no file given"

// deleteTimeout limits how long removing a file from the inbox may take
const deleteTimeout = 3 * time.Second

// failure describes err, which a call that used ctx has returned.
func failure(ctx context.Context, err error) InboxResult {
	kind := errorKindOther
	switch {
	case errors.Is(ctx.Err(), context.Canceled):
		kind = errorKindCancelled
	case local.IsAccessDeniedError(err):
		kind = errorKindAccessDenied
	}
	return InboxResult{Error: err.Error(), Kind: kind}
}

// startJob returns the context for a call of the given job, which is cancelled together with the job. It reports false if the job has been cancelled already.
func startJob(jobID uint64) (context.Context, context.CancelFunc, bool) {
	ctx, cancel := context.WithCancel(context.Background())
	if !startTaildropTransfer(jobID, cancel) {
		cancel()
		return nil, nil, false
	}
	return ctx, cancel, true
}

var cancelledResult = InboxResult{Error: "cancelled", Kind: errorKindCancelled}

// waitingFiles lists the files in the inbox. If it is empty, it waits for up to the given time for the first file to arrive.
func waitingFiles(in Inbox, jobID uint64, wait time.Duration) InboxResult {
	ctx, cancel, ok := startJob(jobID)
	if !ok {
		return cancelledResult
	}
	defer cancel()

	files, err := in.AwaitWaitingFiles(ctx, wait)
	if err != nil {
		return failure(ctx, err)
	}
	result := InboxResult{}
	if len(files) > 0 {
		current, _, err := in.ProfileStatus(ctx)
		if err != nil {
			return failure(ctx, err)
		}
		result.Profile = current.ID
	}
	for _, file := range files {
		result.Files = append(result.Files, InboxFile{Name: file.Name, Size: file.Size})
	}
	return result
}

// countingReader reports the running total of the bytes it has handed out.
type countingReader struct {
	reader io.Reader
	total  int64
	onRead func(total int64)
}

func (r *countingReader) Read(buf []byte) (int, error) {
	n, err := r.reader.Read(buf)
	if n > 0 {
		r.total += int64(n)
		r.onRead(r.total)
	}
	return n, err
}

// fetchFile writes a file of the inbox to the descriptor dest of an empty file, which stays open. No path is opened, so nobody can swap the file in between.
// The file is safely on the disk when this returns without an error, because it is deleted from the inbox next.
func fetchFile(in Inbox, jobID uint64, name string, dest int, onProgress func(total int64)) InboxResult {
	// An empty name would fetch the listing of the inbox instead of a file.
	if name == "" {
		return inboxError(errNoFile)
	}
	if dest < 0 {
		return inboxError("no destination given")
	}
	ctx, cancel, ok := startJob(jobID)
	if !ok {
		return cancelledResult
	}
	defer cancel()

	body, size, err := in.GetWaitingFile(ctx, name)
	if err != nil {
		return failure(ctx, err)
	}
	defer func() { _ = body.Close() }()

	// A duplicate, so that closing it leaves the descriptor of the caller alone.
	fd, err := syscall.Dup(dest)
	if err != nil {
		return failure(ctx, err)
	}
	f := os.NewFile(uintptr(fd), name)
	// Applied before the content is written, like "tailscale file get" does.
	err = quarantine.SetOnFile(f)
	if err == nil {
		var written int64
		written, err = io.Copy(f, &countingReader{reader: body, onRead: onProgress})
		if err == nil && written != size {
			err = fmt.Errorf("received %d of %d bytes", written, size)
		}
	}
	if err == nil {
		err = f.Sync()
	}
	if closeErr := f.Close(); err == nil {
		err = closeErr
	}
	if err != nil {
		return failure(ctx, err)
	}
	return InboxResult{}
}

// deleteFile removes a file from the inbox of the given profile, and fails if another one is active. It is not tied to a job, see deleteTimeout.
//
// shortcut: a switch from outside of KTailctl can still slip in between, the LocalAPI cannot delete conditionally.
func deleteFile(in Inbox, name string, profile ipn.ProfileID, timeout time.Duration) InboxResult {
	if name == "" {
		return inboxError(errNoFile)
	}
	ctx, cancel := context.WithTimeout(context.Background(), timeout)
	defer cancel()
	profileMutex.Lock()
	defer profileMutex.Unlock()
	current, _, err := in.ProfileStatus(ctx)
	if err != nil {
		return failure(ctx, err)
	}
	if current.ID != profile {
		return inboxError("the login profile has changed")
	}
	if err := in.DeleteWaitingFile(ctx, name); err != nil {
		return failure(ctx, err)
	}
	return InboxResult{}
}

func inboxResultJSON(result InboxResult) *C.char {
	j, err := json.Marshal(result)
	if err != nil {
		logCritical(fmt.Sprintf("failed to serialize taildrop inbox result: %v", err))
		return nil
	}
	return C.CString(string(j))
}

func inboxError(msg string) InboxResult {
	return InboxResult{Error: msg, Kind: errorKindOther}
}

// tailscaleTaildropWaitingFiles lists the files that have been received by tailscaled and are waiting in its inbox. If there are none, the call waits for up to
// waitSeconds for a file to arrive, which is how to wait for new files without polling. It must therefore not be made from the UI thread.
//
//export tailscaleTaildropWaitingFiles
func tailscaleTaildropWaitingFiles(jobID uint64, waitSeconds int64) *C.char {
	return inboxResultJSON(waitingFiles(&client, jobID, time.Duration(max(waitSeconds, 0))*time.Second))
}

// tailscaleTaildropFetch writes a file of the inbox to the descriptor dest of an empty file, which is the caller's to close, and to remove if this fails. The file stays in the inbox. While it is copied, callback (if not NULL) is invoked from a Go-managed thread with userdata and the number of bytes
// copied so far. name must be a name that tailscaleTaildropWaitingFiles has returned, and been checked for being safe to use as a file name.
//
// The call blocks until the file is copied and must therefore not be made from the UI thread.
//
//export tailscaleTaildropFetch
func tailscaleTaildropFetch(jobID uint64, name *string, dest C.int, callback C.tailscale_taildrop_progress_callback, userdata unsafe.Pointer) *C.char {
	if name == nil {
		return inboxResultJSON(inboxError("no file or destination given"))
	}
	onProgress := func(total int64) {
		if callback != nil {
			C.tailscale_bridge_taildrop_progress_callback(callback, userdata, C.int64_t(total))
		}
	}
	return inboxResultJSON(fetchFile(&client, jobID, *name, int(dest), onProgress))
}

// tailscaleTaildropDeleteFile removes a file from the inbox of profile, as returned by tailscaleTaildropWaitingFiles. It is not affected by cancelling a job, see deleteTimeout.
//
//export tailscaleTaildropDeleteFile
func tailscaleTaildropDeleteFile(name, profile *string) *C.char {
	if name == nil || profile == nil {
		return inboxResultJSON(inboxError(errNoFile))
	}
	return inboxResultJSON(deleteFile(&client, *name, ipn.ProfileID(*profile), deleteTimeout))
}
