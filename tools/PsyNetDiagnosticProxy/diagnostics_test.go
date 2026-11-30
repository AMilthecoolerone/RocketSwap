package main

import (
	"bytes"
	"strings"
	"testing"
)

func TestParseEnvelope(t *testing.T) {
	raw := []byte("PsyService: Products/GetLoadoutProducts v2\r\nPsyRequestID: PsyNetMessage_X_7\r\n\r\n{\"Loadout\":[\"abc\"]}")
	message := ParseEnvelope(raw)
	if message.Headers["psyservice"] != "Products/GetLoadoutProducts v2" {
		t.Fatalf("service=%q", message.Headers["psyservice"])
	}
	state := collectTrafficState(message.Body)
	if len(state.LoadoutInstances) != 1 || state.LoadoutInstances[0] != "abc" {
		t.Fatalf("loadout=%v", state.LoadoutInstances)
	}
}

func TestParseCurrentWebSocketResponseID(t *testing.T) {
	message := ParseEnvelope([]byte(`{"PsyResponseID":"PsyNetMessage_X_18","Result":{"ProductData":[]}}`))
	if message.Headers["psyrequestid"] != "PsyNetMessage_X_18" {
		t.Fatalf("normalized request id=%q", message.Headers["psyrequestid"])
	}
}

func TestParseResponseIDPseudoHeader(t *testing.T) {
	message := ParseEnvelope([]byte("PsyResponseID: PsyNetMessage_X_15\r\n\r\n{\"Result\":{}}"))
	if message.Headers["psyrequestid"] != "PsyNetMessage_X_15" {
		t.Fatalf("normalized request id=%q", message.Headers["psyrequestid"])
	}
}

func TestTrackedInstanceDiscoveryAndNoTrafficConclusion(t *testing.T) {
	var text bytes.Buffer
	var events bytes.Buffer
	tracker := NewTracker(1234, &text, &events)
	tracker.Handle(ServerToClient, []byte("PsyService: Products/GetPlayerProducts v2\r\nPsyRequestID: one\r\n\r\n{\"Result\":{\"ProductData\":[{\"ProductID\":1234,\"InstanceID\":\"ABC\",\"Attributes\":[{\"Key\":\"Painted\",\"Value\":3}]}]}}"))
	visible := true
	tracker.Mark("before_demo", &visible)
	missing := false
	tracker.Mark("after_respawn", &missing)
	output := text.String()
	for _, expected := range []string{"INSTANCE DISCOVERED: ABC", "NO relevant PsyNet", "BECAME MISSING WITHOUT RELEVANT PSYNET TRAFFIC"} {
		if !strings.Contains(output, expected) {
			t.Fatalf("missing %q in:\n%s", expected, output)
		}
	}
}

func TestGetLoadoutProductsDisappearance(t *testing.T) {
	var text bytes.Buffer
	tracker := NewTracker(1234, &text, &bytes.Buffer{})
	tracker.Handle(ClientToServer, []byte("PsyService: Products/GetLoadoutProducts v2\r\nPsyRequestID: one\r\n\r\n{\"Loadout\":[\"ABC\"]}"))
	tracker.Handle(ServerToClient, []byte("PsyRequestID: one\r\n\r\n{\"Result\":{\"ProductData\":[{\"ProductID\":1234,\"InstanceID\":\"ABC\"}]}}"))
	tracker.Handle(ClientToServer, []byte("PsyService: Products/GetLoadoutProducts v2\r\nPsyRequestID: two\r\n\r\n{\"Loadout\":[\"ABC\"]}"))
	tracker.Handle(ServerToClient, []byte("PsyRequestID: two\r\n\r\n{\"Result\":{\"ProductData\":[]}}"))
	if !strings.Contains(text.String(), "DISAPPEARED") {
		t.Fatalf("expected disappearance alert:\n%s", text.String())
	}
}

func TestUnrelatedEmptyLoadoutResponseDoesNotTriggerDisappearance(t *testing.T) {
	var text bytes.Buffer
	tracker := NewTracker(1234, &text, &bytes.Buffer{})
	tracker.Handle(ServerToClient, []byte("PsyService: Products/GetLoadoutProducts v2\r\nPsyRequestID: one\r\n\r\n{\"Result\":{\"ProductData\":[{\"ProductID\":1234,\"InstanceID\":\"ABC\"}]}}"))
	tracker.Handle(ClientToServer, []byte("PsyService: Products/GetLoadoutProducts v2\r\nPsyRequestID: two\r\n\r\n{\"Loadout\":[\"OTHER\"]}"))
	tracker.Handle(ServerToClient, []byte("PsyRequestID: two\r\n\r\n{\"Result\":{\"ProductData\":[]}}"))
	if strings.Contains(text.String(), "DISAPPEARED") {
		t.Fatalf("unrelated query caused false alert:\n%s", text.String())
	}
}
