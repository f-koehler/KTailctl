package main

import (
	"testing"

	"tailscale.com/ipn"
)

func TestFindProfileID(t *testing.T) {
	profiles := []ipn.LoginProfile{
		{ID: "id1", Name: "alice@example.com", NetworkProfile: ipn.NetworkProfile{DomainName: "alpha.ts.net"}},
		{ID: "id2", Name: "bob@example.com", NetworkProfile: ipn.NetworkProfile{DomainName: "beta.ts.net"}},
		{ID: "id3", Name: "bob@example.com", NetworkProfile: ipn.NetworkProfile{DomainName: "gamma.ts.net"}},
	}

	tests := []struct {
		name    string
		account string
		want    ipn.ProfileID
	}{
		{"by id", "id2", "id2"},
		{"by domain name", "alpha.ts.net", "id1"},
		{"by name", "alice@example.com", "id1"},
		{"ambiguous name picks the last match", "bob@example.com", "id3"},
		{"id takes precedence over name", "id1", "id1"},
		{"no match", "nobody", ""},
	}
	for _, test := range tests {
		t.Run(test.name, func(t *testing.T) {
			if got := findProfileID(profiles, test.account); got != test.want {
				t.Errorf("findProfileID(%q) = %q, want %q", test.account, got, test.want)
			}
		})
	}

	if got := findProfileID(nil, "id1"); got != "" {
		t.Errorf("findProfileID(nil) = %q, want empty", got)
	}
}
