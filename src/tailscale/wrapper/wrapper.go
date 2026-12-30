package main

import "C"

import (
	"context"
	"encoding/json"
	"fmt"
	"os"

	"tailscale.com/client/local"
	"tailscale.com/cmd/tailscale/cli"
	"tailscale.com/ipn"
	"tailscale.com/paths"
)

var client local.Client

//export tailscaleDown
func tailscaleDown() {
	ctx := context.Background()
	status, err := client.Status(ctx)
	if err != nil {
		logCritical(fmt.Sprintf("failed to get tailscale status: %v", err))
		return
	}
	if status.BackendState == "Stopped" {
		logWarning("tailscale already down")
		return
	}

	_, err = client.EditPrefs(ctx, &ipn.MaskedPrefs{
		Prefs: ipn.Prefs{
			WantRunning: false,
		},
		WantRunningSet: true,
	})
	if err != nil {
		logCritical(fmt.Sprintf("failed bring tailscale down: %v", err))
	}
}

//export tailscaleUp
func tailscaleUp() {
	logInfo("tailscale up")
	args := []string{"up"}
	if err := cli.Run(args); err != nil {
		logCritical(fmt.Sprintf("failed to bring tailscale up: %v", err))
	}
}

//export tailscaleStatus
func tailscaleStatus() *C.char {
	status, err := client.Status(context.Background())
	if err != nil {
		logCritical(fmt.Sprintf("failed to get tailscale status: %v", err))
		return nil
	}
	j, err := json.MarshalIndent(status, "", "  ")
	if err != nil {
		logCritical(fmt.Sprintf("failed to serialize tailscale status: %v", err))
		return nil
	}

	return C.CString(string(j))
}

//export tailscaleAccounts
func tailscaleAccounts() *C.char {
	current, all, err := client.ProfileStatus(context.Background())
	if err != nil {
		logCritical(fmt.Sprintf("failed to get account status: %v", err))
		return nil
	}
	accounts := []ipn.LoginProfile{current}
	for _, account := range all {
		if account.ID != current.ID {
			accounts = append(accounts, account)
		}
	}
	j, err := json.MarshalIndent(struct {
		Accounts  []ipn.LoginProfile `json:"accounts"`
		CurrentID ipn.ProfileID      `json:"currentID"`
	}{accounts, current.ID}, "", " ")
	if err != nil {
		logCritical(fmt.Sprintf("failed to create JSON for tailscale accounts: %v", err))
		return nil
	}
	return C.CString(string(j))
}

//export tailscaleSwitchAccount
func tailscaleSwitchAccount(account *string) bool {
	current, all, err := client.ProfileStatus(context.Background())
	if err != nil {
		logCritical(fmt.Sprintf("failed to get account status for switching: %v", err))
		return false
	}

	profileID := findProfileID(all, *account)
	if profileID == "" {
		logCritical(fmt.Sprintf("failed to find profile for account %v", *account))
		return false
	}

	if profileID == current.ID {
		logWarning(fmt.Sprintf("account %v already active", *account))
		return true
	}

	// Not while a file is being deleted from the inbox of the current profile.
	profileMutex.Lock()
	defer profileMutex.Unlock()
	if err := client.SwitchProfile(context.Background(), profileID); err != nil {
		logCritical(fmt.Sprintf("failed to switch profile: %v", err))
		return false
	}

	logInfo("switched account to " + *account)

	return true
}

//export tailscaleDaemonRunning
func tailscaleDaemonRunning() bool {
	_, err := os.Stat(paths.DefaultTailscaledSocket())
	return err == nil
}

func main() {
	// Intentionally empty: required by -buildmode=c-shared, the exported functions are the API.
}
