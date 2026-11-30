package main

import (
	"encoding/json"
	"os"
	"path/filepath"
	"testing"
)

func TestInjectsPendingProductAndConsumesFile(t *testing.T) {
	path := filepath.Join(t.TempDir(), "pending.json")
	product := PendingProduct{
		ProductID: 803, InstanceID: "61647532214137765299144535274131947262",
		Attributes: []map[string]any{{"Key": "Painted", "Value": 13}},
		SeriesID:   1, AddedTimestamp: 1788062200, UpdatedTimestamp: 1788062200,
	}
	data, _ := json.Marshal(product)
	if err := os.WriteFile(path, data, 0o600); err != nil {
		t.Fatal(err)
	}
	injector := NewProductInjector(path, "")
	injector.ObserveRequest([]byte("PsyService: Products/GetPlayerProducts v2\r\nPsyRequestID: request-7\r\n\r\n{}"))
	response := []byte("PsyRequestID: request-7\r\nPsyTime: 123\r\nPsySig: old\r\n\r\n{\"Result\":{\"ProductData\":[]}}")
	mutated, changed, err := injector.MutateResponse(response)
	if err != nil || !changed {
		t.Fatalf("changed=%v err=%v", changed, err)
	}
	envelope := ParseEnvelope(mutated)
	if envelope.Headers["psysig"] == "" || envelope.Headers["psysig"] == "old" {
		t.Fatal("response signature was not replaced")
	}
	var document map[string]any
	if err := json.Unmarshal(envelope.RawBody, &document); err != nil {
		t.Fatal(err)
	}
	result := document["Result"].(map[string]any)
	products := result["ProductData"].([]any)
	if len(products) != 1 || products[0].(map[string]any)["InstanceID"] != normalizeInstanceID(product.InstanceID) {
		t.Fatalf("unexpected ProductData: %#v", products)
	}
	if _, err := os.Stat(path); !os.IsNotExist(err) {
		t.Fatal("pending product file was not consumed")
	}
}

func TestInjectsCurrentWebSocketJSONResponse(t *testing.T) {
	directory := t.TempDir()
	registry := filepath.Join(directory, "spawned.json")
	product := PendingProduct{
		ProductID: 6247, InstanceID: "285052045216059281290440945064497055752",
		Attributes: []map[string]any{}, SeriesID: 1,
	}
	data, _ := json.Marshal([]PendingProduct{product})
	if err := os.WriteFile(registry, data, 0o600); err != nil {
		t.Fatal(err)
	}

	injector := NewProductInjector("", registry)
	injector.ObserveRequest([]byte("PsyService: Products/GetPlayerProducts v2\r\nPsyRequestID: PsyNetMessage_X_18\r\n\r\n{\"UpdatedTimestamp\":\"1788130229\"}"))
	// Current WebSocket replies correlate in the JSON body and an incremental
	// empty result may omit ProductData entirely.
	response := []byte(`{"PsyResponseID":"PsyNetMessage_X_18","Result":{"UpdatedTimestamp":1788132474}}`)
	mutated, changed, err := injector.MutateResponse(response)
	if err != nil || !changed {
		t.Fatalf("changed=%v err=%v response=%s", changed, err, mutated)
	}
	var document map[string]any
	if err := json.Unmarshal(mutated, &document); err != nil {
		t.Fatal(err)
	}
	products := document["Result"].(map[string]any)["ProductData"].([]any)
	if len(products) != 1 || products[0].(map[string]any)["InstanceID"] != normalizeInstanceID(product.InstanceID) {
		t.Fatalf("unexpected ProductData: %#v", products)
	}
}

func TestInjectsSpawnedProductIntoCrossEntitlementStatus(t *testing.T) {
	directory := t.TempDir()
	registry := filepath.Join(directory, "spawned.json")
	product := PendingProduct{ProductID: 6247, InstanceID: "local-mclaren", SeriesID: 1}
	data, _ := json.Marshal([]PendingProduct{product})
	if err := os.WriteFile(registry, data, 0o600); err != nil {
		t.Fatal(err)
	}

	injector := NewProductInjector("", registry)
	injector.ObserveRequest([]byte("PsyService: Products/CrossEntitlement/GetProductStatus v1\r\nPsyRequestID: PsyNetMessage_X_15\r\n\r\n{}"))
	response := []byte(`{"PsyResponseID":"PsyNetMessage_X_15","Result":{"CrossEntitledProductIDs":[100],"LockedProductIDs":[6247,9000]}}`)
	mutated, changed, err := injector.MutateResponse(response)
	if err != nil || !changed {
		t.Fatalf("changed=%v err=%v response=%s", changed, err, mutated)
	}
	var document map[string]any
	if err := json.Unmarshal(mutated, &document); err != nil {
		t.Fatal(err)
	}
	result := document["Result"].(map[string]any)
	cross := result["CrossEntitledProductIDs"].([]any)
	locked := result["LockedProductIDs"].([]any)
	if len(cross) != 2 || int(cross[1].(float64)) != 6247 {
		t.Fatalf("unexpected cross-entitled IDs: %#v", cross)
	}
	if len(locked) != 1 || int(locked[0].(float64)) != 9000 {
		t.Fatalf("unexpected locked IDs: %#v", locked)
	}
}

func TestDoesNotInjectIntoOtherResponse(t *testing.T) {
	path := filepath.Join(t.TempDir(), "pending.json")
	if err := os.WriteFile(path, []byte(`{"ProductID":803,"InstanceID":"123"}`), 0o600); err != nil {
		t.Fatal(err)
	}
	injector := NewProductInjector(path, "")
	injector.ObserveRequest([]byte("PsyService: Skills/GetPlayerSkill v1\r\nPsyRequestID: request-8\r\n\r\n{}"))
	raw := []byte("PsyRequestID: request-8\r\n\r\n{\"Result\":{}}")
	mutated, changed, err := injector.MutateResponse(raw)
	if err != nil || changed || string(mutated) != string(raw) {
		t.Fatalf("unexpected mutation changed=%v err=%v", changed, err)
	}
}

func TestInjectsOnlyRequestedRegistryProductIntoLoadoutResponse(t *testing.T) {
	directory := t.TempDir()
	registry := filepath.Join(directory, "spawned.json")
	wanted := PendingProduct{ProductID: 11996, InstanceID: "282832394050406186402083875314089722047", SeriesID: 1}
	other := PendingProduct{ProductID: 803, InstanceID: "61647532214137765299144535274131947262", SeriesID: 1}
	data, _ := json.Marshal([]PendingProduct{wanted, other})
	if err := os.WriteFile(registry, data, 0o600); err != nil {
		t.Fatal(err)
	}
	injector := NewProductInjector("", registry)
	injector.ObserveRequest([]byte("PsyService: Products/GetLoadoutProducts v2\r\nPsyRequestID: loadout-1\r\n\r\n{\"Loadout\":[\"" + wanted.InstanceID + "\"]}"))
	response := []byte("PsyRequestID: loadout-1\r\nPsyTime: 321\r\nPsySig: old\r\n\r\n{\"Result\":{\"ProductData\":[]}}")
	mutated, changed, err := injector.MutateResponse(response)
	if err != nil || !changed {
		t.Fatalf("changed=%v err=%v", changed, err)
	}
	envelope := ParseEnvelope(mutated)
	var document map[string]any
	if err := json.Unmarshal(envelope.RawBody, &document); err != nil {
		t.Fatal(err)
	}
	products := document["Result"].(map[string]any)["ProductData"].([]any)
	if len(products) != 1 || products[0].(map[string]any)["InstanceID"] != normalizeInstanceID(wanted.InstanceID) {
		t.Fatalf("unexpected ProductData: %#v", products)
	}
	if _, err := os.Stat(registry); err != nil {
		t.Fatalf("registry was not preserved: %v", err)
	}
}

func TestNormalizesLegacyDecimalInstanceID(t *testing.T) {
	decimal := "17586619214739737325343421397200436690"
	want := "0d3b0f45a80143318a494be8d3fa7dd2"
	if got := normalizeInstanceID(decimal); got != want {
		t.Fatalf("normalizeInstanceID() = %q, want %q", got, want)
	}
	if got := normalizeInstanceID(want); got != want {
		t.Fatalf("hex instance changed: %q", got)
	}
}
