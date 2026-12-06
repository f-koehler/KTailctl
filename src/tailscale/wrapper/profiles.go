package main

import "tailscale.com/ipn"

// findProfileID resolves a user supplied account string to a profile ID.
// It tries, in order: the profile ID, the tailnet domain name and the profile
// name. It returns an empty ID if nothing matches.
func findProfileID(profiles []ipn.LoginProfile, account string) ipn.ProfileID {
	for _, profile := range profiles {
		if profile.ID == ipn.ProfileID(account) {
			return profile.ID
		}
	}

	for _, profile := range profiles {
		if profile.NetworkProfile.DomainName == account {
			return profile.ID
		}
	}

	// Unlike the lookups above, this one has always picked the last match.
	var profileID ipn.ProfileID
	for _, profile := range profiles {
		if profile.Name == account {
			profileID = profile.ID
		}
	}
	return profileID
}
