package main

import (
	"bytes"
	"context"
	"encoding/json"
	"errors"
	"io"
	"os"
	"path/filepath"
	"sync"
	"testing"
	"time"

	"tailscale.com/client/local"
	"tailscale.com/client/tailscale/apitype"
)

// fakeInbox implements inbox with functions, a call that is not needed by a test is a mistake of the test.
type fakeInbox struct {
	await  func(ctx context.Context, d time.Duration) ([]apitype.WaitingFile, error)
	get    func(ctx context.Context, name string) (io.ReadCloser, int64, error)
	remove func(ctx context.Context, name string) error
}

func (f *fakeInbox) AwaitWaitingFiles(ctx context.Context, d time.Duration) ([]apitype.WaitingFile, error) {
	return f.await(ctx, d)
}

func (f *fakeInbox) GetWaitingFile(ctx context.Context, name string) (io.ReadCloser, int64, error) {
	return f.get(ctx, name)
}

func (f *fakeInbox) DeleteWaitingFile(ctx context.Context, name string) error {
	return f.remove(ctx, name)
}

// contentOf makes the body of a file in the inbox.
func contentOf(content string) func(context.Context, string) (io.ReadCloser, int64, error) {
	return func(context.Context, string) (io.ReadCloser, int64, error) {
		return io.NopCloser(bytes.NewReader([]byte(content))), int64(len(content)), nil
	}
}

// Job IDs are shared with the other tests, which release the ones they use.
func newJob(t *testing.T, id uint64) uint64 {
	t.Helper()
	t.Cleanup(func() { tailscaleTaildropRelease(id) })
	return id
}

func TestInboxResultJSON(t *testing.T) {
	// The C++ side parses this, so the exact shape is part of the interface.
	for _, tc := range []struct {
		name   string
		result InboxResult
		want   string
	}{
		{"files", InboxResult{Files: []InboxFile{{"a.txt", 12}, {"b c", 0}}}, `{"files":[{"name":"a.txt","size":12},{"name":"b c","size":0}],"error":"","kind":""}`},
		{"nothing to report", InboxResult{}, `{"error":"","kind":""}`},
		{"failure", InboxResult{Error: "no", Kind: errorKindOther}, `{"error":"no","kind":"other"}`},
		{"cancelled", cancelledResult, `{"error":"cancelled","kind":"cancelled"}`},
	} {
		got, err := json.Marshal(tc.result)
		if err != nil || string(got) != tc.want {
			t.Errorf("%s: %s, %v, want %s", tc.name, got, err, tc.want)
		}
	}
}

func TestFailure(t *testing.T) {
	cancelled, cancel := context.WithCancel(context.Background())
	cancel()
	expired, cancelExpired := context.WithDeadline(context.Background(), time.Now().Add(-time.Second))
	defer cancelExpired()

	for _, tc := range []struct {
		name string
		ctx  context.Context
		err  error
		want string
	}{
		{"plain error", context.Background(), errors.New("boom"), errorKindOther},
		{"access denied", context.Background(), &local.AccessDeniedError{}, errorKindAccessDenied},
		{"wrapped access denied", context.Background(), errors.Join(errors.New("context"), &local.AccessDeniedError{}), errorKindAccessDenied},
		{"cancelled", cancelled, context.Canceled, errorKindCancelled},
		// Whatever the call returned, if it was cancelled, that is the reason.
		{"cancelled with another error", cancelled, errors.New("read: connection reset"), errorKindCancelled},
		{"timeout", expired, context.DeadlineExceeded, errorKindOther},
	} {
		if got := failure(tc.ctx, tc.err); got.Kind != tc.want || got.Error != tc.err.Error() {
			t.Errorf("%s: %+v, want kind %q and the message of the error", tc.name, got, tc.want)
		}
	}
}

func TestWaitingFiles(t *testing.T) {
	t.Run("lists the files and waits as long as it was asked to", func(t *testing.T) {
		var waited time.Duration
		in := &fakeInbox{await: func(_ context.Context, d time.Duration) ([]apitype.WaitingFile, error) {
			waited = d
			return []apitype.WaitingFile{{Name: "a.txt", Size: 1}, {Name: "b", Size: 2}}, nil
		}}
		got := waitingFiles(in, newJob(t, 2001), 90*time.Second)
		if len(got.Files) != 2 || got.Files[0] != (InboxFile{"a.txt", 1}) || got.Files[1] != (InboxFile{"b", 2}) || got.Error != "" || got.Kind != "" {
			t.Errorf("result = %+v", got)
		}
		if waited != 90*time.Second {
			t.Errorf("waited for %v", waited)
		}
	})

	t.Run("empty inbox", func(t *testing.T) {
		in := &fakeInbox{await: func(context.Context, time.Duration) ([]apitype.WaitingFile, error) { return nil, nil }}
		if got := waitingFiles(in, newJob(t, 2002), 0); len(got.Files) != 0 || got.Error != "" {
			t.Errorf("result = %+v", got)
		}
	})

	t.Run("no permission", func(t *testing.T) {
		in := &fakeInbox{await: func(context.Context, time.Duration) ([]apitype.WaitingFile, error) {
			return nil, &local.AccessDeniedError{}
		}}
		if got := waitingFiles(in, newJob(t, 2003), 0); got.Kind != errorKindAccessDenied || got.Error == "" {
			t.Errorf("result = %+v", got)
		}
	})

	t.Run("cancelling interrupts the wait", func(t *testing.T) {
		id := newJob(t, 2004)
		waiting := make(chan struct{})
		in := &fakeInbox{await: func(ctx context.Context, _ time.Duration) ([]apitype.WaitingFile, error) {
			close(waiting)
			<-ctx.Done()
			return nil, ctx.Err()
		}}
		results := make(chan InboxResult, 1)
		go func() { results <- waitingFiles(in, id, time.Hour) }()

		<-waiting
		tailscaleTaildropCancel(id)
		select {
		case got := <-results:
			if got.Kind != errorKindCancelled {
				t.Errorf("result = %+v, want it to be cancelled", got)
			}
		case <-time.After(5 * time.Second):
			t.Fatal("the wait was not interrupted")
		}
	})

	t.Run("cancelled before it starts", func(t *testing.T) {
		id := newJob(t, 2005)
		tailscaleTaildropCancel(id)
		in := &fakeInbox{} // must not be used
		if got := waitingFiles(in, id, time.Hour); got.Kind != errorKindCancelled {
			t.Errorf("result = %+v, want it to be cancelled", got)
		}
	})
}

// destination creates the file that is written to, which is the caller's job.
func destination(t *testing.T, content string) string {
	t.Helper()
	path := filepath.Join(t.TempDir(), "partial")
	if err := os.WriteFile(path, []byte(content), 0o600); err != nil {
		t.Fatal(err)
	}
	return path
}

func contentIs(t *testing.T, path, want string) {
	t.Helper()
	got, err := os.ReadFile(filepath.Clean(path))
	if err != nil || string(got) != want {
		t.Errorf("%s contains %q, %v, want %q", path, got, err, want)
	}
}

func noProgress(int64) {}

func TestFetchFileProgress(t *testing.T) {
	t.Run("copies the file and reports the progress", func(t *testing.T) {
		path := destination(t, "")
		var totals []int64
		in := &fakeInbox{get: contentOf("hello world")}
		if got := fetchFile(in, newJob(t, 2101), "hello.txt", path, func(total int64) { totals = append(totals, total) }); got.Error != "" {
			t.Fatalf("result = %+v", got)
		}
		contentIs(t, path, "hello world")
		if len(totals) == 0 || totals[len(totals)-1] != 11 {
			t.Errorf("progress = %v, want it to end with all 11 bytes", totals)
		}
		for i := 1; i < len(totals); i++ {
			if totals[i] < totals[i-1] {
				t.Errorf("progress goes backwards: %v", totals)
			}
		}
	})
}

func TestFetchFile(t *testing.T) {
	t.Run("asks for the file by its name", func(t *testing.T) {
		var asked string
		in := &fakeInbox{get: func(_ context.Context, name string) (io.ReadCloser, int64, error) {
			asked = name
			return contentOf("x")(context.Background(), name)
		}}
		fetchFile(in, newJob(t, 2102), "a b.txt", destination(t, ""), noProgress)
		if asked != "a b.txt" {
			t.Errorf("asked for %q", asked)
		}
	})

	t.Run("replaces what is in the file", func(t *testing.T) {
		path := destination(t, "much longer than what is received")
		in := &fakeInbox{get: contentOf("short")}
		if got := fetchFile(in, newJob(t, 2103), "a", path, noProgress); got.Error != "" {
			t.Fatalf("result = %+v", got)
		}
		contentIs(t, path, "short")
	})
}

func TestFetchFileFails(t *testing.T) {
	t.Run("fails if the body is shorter than announced", func(t *testing.T) {
		path := destination(t, "")
		in := &fakeInbox{get: func(context.Context, string) (io.ReadCloser, int64, error) {
			return io.NopCloser(bytes.NewReader([]byte("01234"))), 10, nil
		}}
		if got := fetchFile(in, newJob(t, 2104), "a", path, noProgress); got.Error == "" || got.Kind != errorKindOther {
			t.Errorf("result = %+v, want a failure", got)
		}
	})

	t.Run("fails if the body is longer than announced", func(t *testing.T) {
		in := &fakeInbox{get: func(context.Context, string) (io.ReadCloser, int64, error) {
			return io.NopCloser(bytes.NewReader([]byte("0123456789"))), 5, nil
		}}
		if got := fetchFile(in, newJob(t, 2105), "a", destination(t, ""), noProgress); got.Error == "" {
			t.Errorf("result = %+v, want a failure", got)
		}
	})

	t.Run("fails if the file to write to does not exist, and does not create it", func(t *testing.T) {
		path := filepath.Join(t.TempDir(), "missing")
		in := &fakeInbox{get: contentOf("x")}
		if got := fetchFile(in, newJob(t, 2107), "a", path, noProgress); got.Error == "" {
			t.Errorf("result = %+v, want a failure", got)
		}
		if _, err := os.Lstat(path); err == nil {
			t.Error("the file was created")
		}
	})

	t.Run("reports why the inbox refuses", func(t *testing.T) {
		for kind, err := range map[string]error{
			errorKindAccessDenied: &local.AccessDeniedError{},
			errorKindOther:        errors.New("HTTP 404 Not Found"),
		} {
			path := destination(t, "untouched")
			in := &fakeInbox{get: func(context.Context, string) (io.ReadCloser, int64, error) { return nil, 0, err }}
			if got := fetchFile(in, newJob(t, 2108), "a", path, noProgress); got.Kind != kind {
				t.Errorf("result = %+v, want the kind %q", got, kind)
			}
			// Nothing is written if there is nothing to write.
			contentIs(t, path, "untouched")
		}
	})
}

func TestFetchFileCancel(t *testing.T) {
	t.Run("cancelling interrupts the copy", func(t *testing.T) {
		id := newJob(t, 2109)
		started := make(chan struct{})
		var once sync.Once
		in := &fakeInbox{get: func(ctx context.Context, _ string) (io.ReadCloser, int64, error) {
			return io.NopCloser(&stallingReader{ctx: ctx, onStall: func() { once.Do(func() { close(started) }) }}), 10, nil
		}}
		path := destination(t, "")
		results := make(chan InboxResult, 1)
		go func() { results <- fetchFile(in, id, "a", path, noProgress) }()

		<-started
		tailscaleTaildropCancel(id)
		select {
		case got := <-results:
			if got.Kind != errorKindCancelled {
				t.Errorf("result = %+v, want it to be cancelled", got)
			}
		case <-time.After(5 * time.Second):
			t.Fatal("the copy was not interrupted")
		}
	})

	t.Run("cancelled before it starts", func(t *testing.T) {
		id := newJob(t, 2110)
		tailscaleTaildropCancel(id)
		if got := fetchFile(&fakeInbox{}, id, "a", destination(t, ""), noProgress); got.Kind != errorKindCancelled {
			t.Errorf("result = %+v, want it to be cancelled", got)
		}
	})
}

// stallingReader delivers some bytes and then blocks like a transfer that is stuck, until the context ends.
type stallingReader struct {
	ctx     context.Context
	onStall func()
	sent    bool
}

func (r *stallingReader) Read(p []byte) (int, error) {
	if !r.sent {
		r.sent = true
		return copy(p, "01234"), nil
	}
	r.onStall()
	<-r.ctx.Done()
	return 0, r.ctx.Err()
}

// A file that has been saved must leave the inbox, even if the job is cancelled in that moment, otherwise it would be saved a second time.
func TestDeleteFile(t *testing.T) {
	t.Run("is not affected by a cancelled job", func(t *testing.T) {
		id := newJob(t, 2201)
		tailscaleTaildropCancel(id)

		var deleted string
		var ctxErr error
		var hasDeadline bool
		in := &fakeInbox{remove: func(ctx context.Context, name string) error {
			deleted, ctxErr = name, ctx.Err()
			_, hasDeadline = ctx.Deadline()
			return nil
		}}
		if got := deleteFile(in, "a b.txt", time.Minute); got.Error != "" {
			t.Fatalf("result = %+v", got)
		}
		if deleted != "a b.txt" || ctxErr != nil {
			t.Errorf("deleted %q with the context error %v", deleted, ctxErr)
		}
		if !hasDeadline {
			t.Error("deleting a file may take forever")
		}
	})

	t.Run("gives up on a tailscaled that does not answer", func(t *testing.T) {
		in := &fakeInbox{remove: func(ctx context.Context, _ string) error {
			<-ctx.Done()
			return ctx.Err()
		}}
		got := deleteFile(in, "a", 50*time.Millisecond)
		// Not "cancelled", which would be taken for a stop.
		if got.Error == "" || got.Kind != errorKindOther {
			t.Errorf("result = %+v", got)
		}
	})

	t.Run("reports why the inbox refuses", func(t *testing.T) {
		in := &fakeInbox{remove: func(context.Context, string) error { return &local.AccessDeniedError{} }}
		if got := deleteFile(in, "a", time.Minute); got.Kind != errorKindAccessDenied {
			t.Errorf("result = %+v", got)
		}
	})
}

// Nothing may reach the inbox here, so the fake has no functions and a call to it panics.
func TestInvalidArguments(t *testing.T) {
	in := &fakeInbox{}
	for what, result := range map[string]InboxResult{
		"fetch with an empty file":     fetchFile(in, newJob(t, 2301), "", "/tmp/partial", nil),
		"fetch with empty destination": fetchFile(in, newJob(t, 2302), "a.txt", "", nil),
		"delete with an empty file":    deleteFile(in, "", time.Minute),
	} {
		if result.Error == "" || result.Kind != errorKindOther {
			t.Errorf("%s: %+v", what, result)
		}
	}

	// The exports must not dereference a missing string.
	name := "a.txt"
	tailscaleTaildropFetch(2303, nil, &name, nil, nil)
	tailscaleTaildropFetch(2303, &name, nil, nil, nil)
	tailscaleTaildropDeleteFile(nil)
}
