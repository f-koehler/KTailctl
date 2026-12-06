package main

import "C"
import (
	"context"
	"encoding/json"
	"fmt"

	"tailscale.com/ipn"
	"tailscale.com/tailcfg"
	"tailscale.com/types/preftype"
)

//export tailscalePrefs
func tailscalePrefs() *C.char {
	curPrefs, err := client.GetPrefs(context.Background())
	if err != nil {
		logCritical(fmt.Sprintf("failed to get tailscale preferences: %v", err))
		return nil
	}
	j, err := json.MarshalIndent(curPrefs, "", "  ")
	if err != nil {
		logCritical(fmt.Sprintf("failed to serialize tailscale preferences: %v", err))
		return nil
	}
	return C.CString(string(j))
}

//export tailscaleSetPreferences
func tailscaleSetPreferences(jsonStr *string) bool {
	if jsonStr == nil {
		logWarning("empty preferences JSON, nothing to do")
		return false
	}

	ctx := context.Background()

	curPrefs, err := client.GetPrefs(ctx)
	if err != nil {
		logCritical(fmt.Sprintf("failed to get current tailscale preferences: %v", err))
		return false
	}
	maskedPrefs := &ipn.MaskedPrefs{
		Prefs: *curPrefs,
	}

	var prefs map[string]json.RawMessage
	if err := json.Unmarshal([]byte(*jsonStr), &prefs); err != nil {
		logCritical(fmt.Sprintf("failed to parse preferences JSON: %v", err))
		return false
	}
	logCritical(fmt.Sprintf("setting %d prefs", len(prefs)))
	for key, raw := range prefs {
		switch key {
		case "ExitNodeAllowLANAccess":
			var value bool
			if err := json.Unmarshal(raw, &value); err != nil {
				logCritical(fmt.Sprintf("failed to parse ExitNodeAllowLANAccess: %v", err))
				return false
			}
			maskedPrefs.ExitNodeAllowLANAccess = value
			maskedPrefs.ExitNodeAllowLANAccessSet = true
		case "RouteAll":
			var value bool
			if err := json.Unmarshal(raw, &value); err != nil {
				logCritical(fmt.Sprintf("failed to parse RouteAll: %v", err))
				return false
			}
			maskedPrefs.RouteAll = value
			maskedPrefs.RouteAllSet = true
		case "RunWebClient":
			var value bool
			if err := json.Unmarshal(raw, &value); err != nil {
				logCritical(fmt.Sprintf("failed to parse RunWebClient: %v", err))
				return false
			}
			maskedPrefs.RunWebClient = value
			maskedPrefs.RunWebClientSet = true
		case "NoStatefulFiltering":
			var value bool
			if err := json.Unmarshal(raw, &value); err != nil {
				logCritical(fmt.Sprintf("failed to parse NoStatefulFiltering: %v", err))
				return false
			}
			maskedPrefs.NoStatefulFiltering.Set(value)
			maskedPrefs.NoStatefulFilteringSet = true
		case "PostureChecking":
			var value bool
			if err := json.Unmarshal(raw, &value); err != nil {
				logCritical(fmt.Sprintf("failed to parse PostureChecking: %v", err))
				return false
			}
			maskedPrefs.PostureChecking = value
			maskedPrefs.PostureCheckingSet = true
		case "NetfilterMode":
			var value int
			if err := json.Unmarshal(raw, &value); err != nil {
				logCritical(fmt.Sprintf("failed to parse NetfilterMode: %v", err))
				return false
			}
			maskedPrefs.NetfilterMode = preftype.NetfilterMode(value)
			maskedPrefs.NetfilterModeSet = true
		case "CorpDNS":
			var value bool
			if err := json.Unmarshal(raw, &value); err != nil {
				logCritical(fmt.Sprintf("failed to parse CorpDNS: %v", err))
				return false
			}
			maskedPrefs.CorpDNS = value
			maskedPrefs.CorpDNSSet = true
		case "ShieldsUp":
			var value bool
			if err := json.Unmarshal(raw, &value); err != nil {
				logCritical(fmt.Sprintf("failed to parse ShieldsUp: %v", err))
				return false
			}
			maskedPrefs.ShieldsUp = value
			maskedPrefs.ShieldsUpSet = true
		case "RunSSH":
			var value bool
			if err := json.Unmarshal(raw, &value); err != nil {
				logCritical(fmt.Sprintf("failed to parse RunSSH: %v", err))
				return false
			}
			maskedPrefs.RunSSH = value
			maskedPrefs.RunSSHSet = true
		case "Hostname":
			var value string
			if err := json.Unmarshal(raw, &value); err != nil {
				logCritical(fmt.Sprintf("failed to parse Hostname: %v", err))
				return false
			}
			maskedPrefs.Hostname = value
			maskedPrefs.HostnameSet = true
		case "ExitNodeID":
			var value string
			if err := json.Unmarshal(raw, &value); err != nil {
				logCritical(fmt.Sprintf("failed to parse ExitNodeID: %v", err))
				return false
			}
			maskedPrefs.ExitNodeID = tailcfg.StableNodeID(value)
			maskedPrefs.ExitNodeIDSet = true
		case "ProfileName":
			var value string
			if err := json.Unmarshal(raw, &value); err != nil {
				logCritical(fmt.Sprintf("failed to parse ProfileName: %v", err))
				return false
			}
			maskedPrefs.ProfileName = value
			maskedPrefs.ProfileNameSet = true
		}
	}

	curPrefs.ApplyEdits(maskedPrefs)
	if err = client.CheckPrefs(ctx, curPrefs); err != nil {
		logCritical(fmt.Sprintf("failed tailscale preferences check: %v", err))
	}
	_, err = client.EditPrefs(ctx, maskedPrefs)
	if err != nil {
		logCritical(fmt.Sprintf("failed to set tailscale preferences: %v", err))
		return false
	}

	return true
}

// func applyPrefs(newPrefs *ipn.MaskedPrefs) bool {
// 	ctx := context.Background()
// 	curPrefs, err := client.GetPrefs(ctx)
// 	if err != nil {
// 		logCritical(fmt.Sprintf("failed to get tailscale preferences: %v", err))
// 		return false
// 	}
// 	curPrefs.ApplyEdits(newPrefs)
// 	if err = client.CheckPrefs(ctx, curPrefs); err != nil {
// 		logCritical(fmt.Sprintf("failed to check tailscale preferences: %v", err))
// 		return false
// 	}
// 	_, err = client.EditPrefs(ctx, newPrefs)
// 	if err != nil {
// 		logCritical(fmt.Sprintf("failed to set tailscale preferences: %v", err))
// 		return false
// 	}
// 	return true
// }
//
// //export tailscaleSetAcceptRoutes
// func tailscaleSetAcceptRoutes(accept_routes *bool) bool {
// 	args := []string{"set", "--accept-routes=" + strconv.FormatBool(*accept_routes)}
// 	err := cli.Run(args)
// 	if err != nil {
// 		logCritical(fmt.Sprintf("failed to set accept routes: %v", err))
// 		return false
// 	}
// 	logInfo(fmt.Sprintf("set accept routes to %v", *accept_routes))
// 	return true
// }
//
// //export tailscaleSetExitNodeAllowLanAccess
// func tailscaleSetExitNodeAllowLanAccess(allow_lan_access *bool) bool {
// 	args := []string{"set", "--exit-node-allow-lan-access=" + strconv.FormatBool(*allow_lan_access)}
// 	err := cli.Run(args)
// 	if err != nil {
// 		logCritical(fmt.Sprintf("failed to set allow LAN access: %v", err))
// 		return false
// 	}
// 	logInfo(fmt.Sprintf("set allow LAN access to %v", *allow_lan_access))
// 	return true
// }
//
// //export tailscaleSetAdvertiseExitNode
// func tailscaleSetAdvertiseExitNode(exit_node *bool) bool {
// 	args := []string{"set", "--advertise-exit-node=" + strconv.FormatBool(*exit_node)}
// 	if err := cli.Run(args); err != nil {
// 		logCritical(fmt.Sprintf("failed to set advertise exit node: %v", err))
// 		return false
// 	}
// 	logInfo(fmt.Sprintf("set advertise exit node to %v", *exit_node))
// 	return true
// }
//
// //export tailscaleSetExitNode
// func tailscaleSetExitNode(exit_node *string) bool {
// 	curPrefs, err := client.GetPrefs(context.Background())
// 	if err != nil {
// 		logCritical(fmt.Sprintf("failed to get tailscale preferences: %v", err))
// 		return false
// 	}
//
// 	if curPrefs.ExitNodeIP.String() == *exit_node {
// 		logWarning(fmt.Sprintf("exit node already set to %v", *exit_node))
// 		return false
// 	}
//
// 	status, err := client.Status(context.Background())
// 	if err != nil {
// 		logCritical(fmt.Sprintf("failed to get tailscale status: %v", err))
// 		return false
// 	}
//
// 	prefs := &ipn.MaskedPrefs{}
// 	if *exit_node != "" {
// 		err = prefs.Prefs.SetExitNodeIP(*exit_node, status)
// 	} else {
// 		prefs.Prefs.ClearExitNode()
// 	}
// 	prefs.ExitNodeIPSet = true
// 	prefs.ExitNodeIDSet = true
// 	if err != nil {
// 		logCritical(fmt.Sprintf("failed to set exit node in prefs object: %v", err))
// 		return false
// 	}
//
// 	logInfo(fmt.Sprintf("set exit node to %v", *exit_node))
// 	return applyPrefs(prefs)
// }

//export tailscaleSuggestExitNode
func tailscaleSuggestExitNode() *C.char {
	res, err := client.SuggestExitNode(context.Background())
	if err != nil {
		logCritical(fmt.Sprintf("failed to suggest exit node: %v", err))
		return nil
	}
	return C.CString(string(res.ID))
}

//
// //export tailscaleSetAcceptDns
// func tailscaleSetAcceptDns(accept_dns *bool) bool {
// 	var cur bool
// 	tailscaleGetAcceptDns(&cur)
// 	if cur == *accept_dns {
// 		logWarning(fmt.Sprintf("accept dns already set to %v", *accept_dns))
// 		return true
// 	}
//
// 	logInfo(fmt.Sprintf("set accept dns to %v", *accept_dns))
// 	return applyPrefs(&ipn.MaskedPrefs{
// 		Prefs: ipn.Prefs{
// 			CorpDNS: *accept_dns,
// 		},
// 		CorpDNSSet: true,
// 	})
// }
//
// //export tailscaleSetHostname
// func tailscaleSetHostname(hostname *string) bool {
// 	ctx := context.Background()
// 	status, err := client.Status(ctx)
// 	if err != nil {
// 		logCritical(fmt.Sprintf("failed to get tailscale status: %v", err))
// 		return false
// 	}
//
// 	if status.Self.HostName == *hostname {
// 		logWarning(fmt.Sprintf("hostname already set to %v", *hostname))
// 		return true
// 	}
//
// 	logInfo(fmt.Sprintf("set hostname to %v", *hostname))
// 	return applyPrefs(&ipn.MaskedPrefs{
// 		Prefs: ipn.Prefs{
// 			Hostname: *hostname,
// 		},
// 		HostnameSet: true,
// 	})
// }
//
// //export tailscaleSetOperatorUser
// func tailscaleSetOperatorUser(user *string) bool {
// 	curPrefs, err := client.GetPrefs(context.Background())
// 	if err != nil {
// 		logCritical(fmt.Sprintf("failed to get tailscale preferences: %v", err))
// 		return false
// 	}
//
// 	if curPrefs.OperatorUser == *user {
// 		logWarning(fmt.Sprintf("operator user already set to %v", *user))
// 		return true
// 	}
//
// 	logInfo(fmt.Sprintf("set operator user to %v", *user))
// 	return applyPrefs(&ipn.MaskedPrefs{
// 		Prefs: ipn.Prefs{
// 			OperatorUser: *user,
// 		},
// 		OperatorUserSet: true,
// 	})
// }
//
// //export tailscaleIsOperator
// func tailscaleIsOperator() bool {
// 	curPrefs, err := client.GetPrefs(context.Background())
// 	if err != nil {
// 		logCritical(fmt.Sprintf("failed to get tailscale preferences: %v", err))
// 		return false
// 	}
//
// 	user, err := user.Current()
// 	if err != nil {
// 		logCritical(fmt.Sprintf("failed to get current user: %v", err))
// 		return false
// 	}
//
// 	return user.Username == curPrefs.OperatorUser
// }
//
// //export tailscaleSetShieldsUp
// func tailscaleSetShieldsUp(shields_up *bool) bool {
// 	var cur bool
// 	tailscaleGetShieldsUp(&cur)
// 	if cur == *shields_up {
// 		logWarning(fmt.Sprintf("shields-up already set to %v", *shields_up))
// 		return true
// 	}
//
// 	logInfo(fmt.Sprintf("set shields up to %v", *shields_up))
// 	return applyPrefs(&ipn.MaskedPrefs{
// 		Prefs: ipn.Prefs{
// 			ShieldsUp: *shields_up,
// 		},
// 		ShieldsUpSet: true,
// 	})
// }
//
// //export tailscaleSetSsh
// func tailscaleSetSsh(ssh *bool) bool {
// 	var cur bool
// 	tailscaleGetSsh(&cur)
// 	if cur == *ssh {
// 		logWarning(fmt.Sprintf("ssh already set to %v", *ssh))
// 		return true
// 	}
//
// 	logInfo(fmt.Sprintf("set ssh to %v", *ssh))
// 	return applyPrefs(&ipn.MaskedPrefs{
// 		Prefs: ipn.Prefs{
// 			RunSSH: *ssh,
// 		},
// 		RunSSHSet: true,
// 	})
// }
//
// //export tailscaleSetWebclient
// func tailscaleSetWebclient(webclient *bool) bool {
// 	var cur bool
// 	tailscaleGetWebclient(&cur)
// 	if cur == *webclient {
// 		logWarning(fmt.Sprintf("webclient already set to %v", *webclient))
// 		return true
// 	}
//
// 	logInfo(fmt.Sprintf("set webclient to %v", *webclient))
// 	return applyPrefs(&ipn.MaskedPrefs{
// 		Prefs: ipn.Prefs{
// 			RunWebClient: *webclient,
// 		},
// 		RunWebClientSet: true,
// 	})
// }
