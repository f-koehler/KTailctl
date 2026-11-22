package main

import (
	"context"
	"testing"
)

func TestTaildropCancellation(t *testing.T) {
	// Starts a transfer the way tailscaleTaildropSendFile does.
	start := func(t *testing.T, jobID uint64) (context.Context, bool) {
		t.Helper()
		ctx, cancel := context.WithCancel(context.Background())
		t.Cleanup(cancel)
		return ctx, startTaildropTransfer(jobID, cancel)
	}

	t.Run("before the first file", func(t *testing.T) {
		const jobID = 1
		defer tailscaleTaildropRelease(jobID)

		tailscaleTaildropCancel(jobID)
		if _, ok := start(t, jobID); ok {
			t.Error("transfer started although the job was cancelled")
		}
	})

	t.Run("while sending a file", func(t *testing.T) {
		const jobID = 2
		defer tailscaleTaildropRelease(jobID)

		ctx, ok := start(t, jobID)
		if !ok {
			t.Fatal("transfer did not start")
		}
		tailscaleTaildropCancel(jobID)
		if ctx.Err() == nil {
			t.Error("running transfer was not cancelled")
		}
	})

	t.Run("in between two files", func(t *testing.T) {
		const jobID = 3
		defer tailscaleTaildropRelease(jobID)

		if _, ok := start(t, jobID); !ok {
			t.Fatal("first transfer did not start")
		}
		tailscaleTaildropCancel(jobID)
		if _, ok := start(t, jobID); ok {
			t.Error("next transfer started although the job was cancelled")
		}
	})

	t.Run("release frees the job", func(t *testing.T) {
		const jobID = 4

		tailscaleTaildropCancel(jobID)
		tailscaleTaildropRelease(jobID)
		defer tailscaleTaildropRelease(jobID)
		if _, ok := start(t, jobID); !ok {
			t.Error("released job is still cancelled")
		}
	})
}
