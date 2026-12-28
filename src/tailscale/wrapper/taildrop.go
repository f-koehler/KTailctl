package main

// #include <stdint.h>
// typedef void (*tailscale_taildrop_progress_callback)(void *userdata, int64_t bytes_sent);
// extern void tailscale_bridge_taildrop_progress_callback(tailscale_taildrop_progress_callback cb, void *userdata, int64_t bytes_sent);
import "C"

import (
	"context"
	"errors"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"sync"
	"unsafe"

	"tailscale.com/tailcfg"
)

// Taildrop send jobs are identified by an ID chosen by the C++ side. A single
// job may consist of several files sent one after another.
//
// A job can be cancelled at any time: before its first file starts, while a file
// is being sent and in between two files. The cancellation is therefore recorded
// on the job, in addition to aborting the running transfer.
//
// Entries are created by whichever of tailscaleTaildropSendFile or
// tailscaleTaildropCancel runs first. The C++ side must call
// tailscaleTaildropRelease once the job is done to free the entry.
//
// The calls for receiving files (taildrop_receive.go) use the same entries, so
// an ID must not be used for a send job and for receiving at the same time.
type taildropJob struct {
	cancelled bool
	// Cancels the most recently started transfer, calling it after that transfer has finished has no effect.
	cancelTransfer context.CancelFunc
}

var (
	taildropJobsMutex sync.Mutex
	taildropJobs      = map[uint64]*taildropJob{}
)

// taildropJobLocked returns the job with the given ID, creating it if necessary. taildropJobsMutex must be held.
func taildropJobLocked(jobID uint64) *taildropJob {
	job, ok := taildropJobs[jobID]
	if !ok {
		job = &taildropJob{}
		taildropJobs[jobID] = job
	}
	return job
}

// startTaildropTransfer registers how to cancel the transfer that is about to start. It returns false if the job has been cancelled already.
func startTaildropTransfer(jobID uint64, cancel context.CancelFunc) bool {
	taildropJobsMutex.Lock()
	defer taildropJobsMutex.Unlock()
	job := taildropJobLocked(jobID)
	if job.cancelled {
		return false
	}
	job.cancelTransfer = cancel
	return true
}

// progressReader counts the bytes consumed from the underlying reader and
// reports the running total for the current file through a C callback.
//
// Note that this measures how much of the file has been handed to the local
// tailscaled, which is a close approximation of the transfer progress since the
// daemon streams the body straight to the peer.
type progressReader struct {
	reader   io.Reader
	total    int64
	callback C.tailscale_taildrop_progress_callback
	userdata unsafe.Pointer
}

func (r *progressReader) Read(buf []byte) (int, error) {
	n, err := r.reader.Read(buf)
	if n > 0 {
		r.total += int64(n)
		if r.callback != nil {
			C.tailscale_bridge_taildrop_progress_callback(r.callback, r.userdata, C.int64_t(r.total))
		}
	}
	return n, err
}

func sendFile(ctx context.Context, peerID, path string, reader *progressReader) error {
	file, err := os.Open(filepath.Clean(path))
	if err != nil {
		return fmt.Errorf("failed to open file: %w", err)
	}
	defer func() { _ = file.Close() }()

	stat, err := file.Stat()
	if err != nil {
		return fmt.Errorf("failed to stat file: %w", err)
	}
	if !stat.Mode().IsRegular() {
		return fmt.Errorf("%s is not a regular file", path)
	}

	size := stat.Size()
	reader.reader = io.LimitReader(file, size)

	if err := client.PushFile(ctx, tailcfg.StableNodeID(peerID), size, filepath.Base(path), reader); err != nil {
		if errors.Is(err, context.Canceled) || ctx.Err() != nil {
			return errors.New("transfer cancelled")
		}
		return fmt.Errorf("failed to send file: %w", err)
	}
	return nil
}

// tailscaleTaildropSendFile sends a single file via Taildrop to the peer with the given stable node ID.
//
// The call blocks until the transfer is done and must therefore not be made from the UI thread. While the file is uploaded, callback (if not NULL) is invoked from a Go-managed thread with userdata and the number of bytes of this file sent so far.
//
// Returns NULL on success, or a malloc'd error message that the caller must free.
//
//export tailscaleTaildropSendFile
func tailscaleTaildropSendFile(jobID uint64, peerID, path *string, callback C.tailscale_taildrop_progress_callback, userdata unsafe.Pointer) *C.char {
	if peerID == nil || *peerID == "" {
		return C.CString("no peer given")
	}
	if path == nil || *path == "" {
		return C.CString("no file given")
	}

	ctx, cancel := context.WithCancel(context.Background())
	defer cancel()
	if !startTaildropTransfer(jobID, cancel) {
		return C.CString("transfer cancelled")
	}

	reader := &progressReader{callback: callback, userdata: userdata}
	if err := sendFile(ctx, *peerID, *path, reader); err != nil {
		logWarning(fmt.Sprintf("taildrop: sending %s to %s failed: %v", *path, *peerID, err))
		return C.CString(err.Error())
	}
	logInfo(fmt.Sprintf("taildrop: sent %s to %s", *path, *peerID))
	return nil
}

// tailscaleTaildropCancel aborts the running and all future transfers of the given job.
//
//export tailscaleTaildropCancel
func tailscaleTaildropCancel(jobID uint64) {
	taildropJobsMutex.Lock()
	defer taildropJobsMutex.Unlock()
	job := taildropJobLocked(jobID)
	job.cancelled = true
	if job.cancelTransfer != nil {
		job.cancelTransfer()
	}
}

// tailscaleTaildropRelease frees the bookkeeping of a finished job. It must be called once no more tailscaleTaildropSendFile calls will be made for the job.
//
//export tailscaleTaildropRelease
func tailscaleTaildropRelease(jobID uint64) {
	taildropJobsMutex.Lock()
	defer taildropJobsMutex.Unlock()
	delete(taildropJobs, jobID)
}
