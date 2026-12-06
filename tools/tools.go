//go:build tools

package tools

import (
	// Pins golangci-lint to the version in go.mod.
	_ "github.com/golangci/golangci-lint/v2/cmd/golangci-lint"
	// Pins govulncheck to the version in go.mod.
	_ "golang.org/x/vuln/cmd/govulncheck"
	// Pins shfmt to the version in go.mod.
	_ "mvdan.cc/sh/v3/cmd/shfmt"
)
