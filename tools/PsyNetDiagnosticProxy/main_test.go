package main

import "testing"

func TestServiceFromRPCPath(t *testing.T) {
	tests := map[string]string{
		"/rpc/Auth/AuthPlayer/v2":                  "Auth/AuthPlayer v2",
		"/rpc/Products/GetPlayerProducts/v2":       "Products/GetPlayerProducts v2",
		"/rpc/Products/GetLoadoutProducts/v2?x=1":  "Products/GetLoadoutProducts v2",
		"/v2/Config/BattleCars/123/Prod/Epic/INT/": "",
		"/rpc/Auth/AuthPlayer/not-a-version":       "",
	}
	for path, want := range tests {
		if got := serviceFromRPCPath(path); got != want {
			t.Errorf("serviceFromRPCPath(%q) = %q, want %q", path, got, want)
		}
	}
}
