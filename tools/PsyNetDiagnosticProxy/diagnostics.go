package main

import (
	"bytes"
	"encoding/json"
	"fmt"
	"io"
	"sort"
	"strconv"
	"strings"
	"sync"
	"time"
)

type Direction string

const (
	ClientToServer Direction = "Client -> Server"
	ServerToClient Direction = "Server -> Client"
)

type Envelope struct {
	Headers map[string]string
	Body    any
	RawBody json.RawMessage
}

type ProductRecord struct {
	ProductID        int    `json:"productId"`
	InstanceID       string `json:"instanceId,omitempty"`
	SeriesID         int    `json:"seriesId,omitempty"`
	Attributes       any    `json:"attributes,omitempty"`
	AddedTimestamp   any    `json:"addedTimestamp,omitempty"`
	UpdatedTimestamp any    `json:"updatedTimestamp,omitempty"`
}

type TrafficState struct {
	Products         map[string]ProductRecord `json:"products"`
	LoadoutInstances []string                 `json:"loadoutInstances,omitempty"`
	PlayerIDs        []string                 `json:"playerIds,omitempty"`
}

type Snapshot struct {
	Name       string                  `json:"name"`
	At         time.Time               `json:"at"`
	Visible    *bool                   `json:"visible,omitempty"`
	ByService  map[string]TrafficState `json:"byService"`
	RPCsSince  int                     `json:"relevantRpcsSincePreviousMarker"`
	LastRPCAt  *time.Time              `json:"lastRelevantRpcAt,omitempty"`
	InstanceID []string                `json:"trackedInstanceIds,omitempty"`
}

type pendingRequest struct {
	Service string
	At      time.Time
	Body    any
}

type eventWriter struct {
	text io.Writer
	json io.Writer
	mu   sync.Mutex
}

func (w *eventWriter) writeText(at time.Time, format string, args ...any) {
	w.mu.Lock()
	defer w.mu.Unlock()
	fmt.Fprintf(w.text, "%s - %s\n", at.Format("15:04:05.000"), fmt.Sprintf(format, args...))
}

func (w *eventWriter) writeJSON(value any) {
	w.mu.Lock()
	defer w.mu.Unlock()
	_ = json.NewEncoder(w.json).Encode(value)
}

type Tracker struct {
	mu               sync.Mutex
	trackedProductID int
	trackedInstances map[string]struct{}
	pending          map[string]pendingRequest
	state            map[string]TrafficState
	snapshots        []Snapshot
	rpcsSinceMarker  int
	lastRelevantRPC  *time.Time
	lastVisibility   *bool
	out              *eventWriter
}

func NewTracker(productID int, textOut, jsonOut io.Writer) *Tracker {
	return &Tracker{
		trackedProductID: productID,
		trackedInstances: make(map[string]struct{}),
		pending:          make(map[string]pendingRequest),
		state:            make(map[string]TrafficState),
		out:              &eventWriter{text: textOut, json: jsonOut},
	}
}

func ParseEnvelope(raw []byte) Envelope {
	normalized := bytes.ReplaceAll(raw, []byte("\r\n"), []byte("\n"))
	parts := bytes.SplitN(normalized, []byte("\n\n"), 2)
	headers := make(map[string]string)
	body := normalized
	if len(parts) == 2 {
		body = parts[1]
		for _, line := range strings.Split(string(parts[0]), "\n") {
			key, value, ok := strings.Cut(line, ":")
			if ok {
				headers[strings.ToLower(strings.TrimSpace(key))] = strings.TrimSpace(value)
			}
		}
	}
	if headers["psyrequestid"] == "" && headers["psyresponseid"] != "" {
		headers["psyrequestid"] = headers["psyresponseid"]
	}
	body = bytes.TrimSpace(body)
	var decoded any
	if len(body) > 0 {
		_ = json.Unmarshal(body, &decoded)
	}
	// Current PsyNet WebSocket replies are JSON envelopes. They correlate to
	// requests with PsyResponseID in the body rather than a PsyRequestID
	// pseudo-header. Normalize that value so the injector and diagnostics can
	// use one request-id path for both HTTP-like and JSON response forms.
	if document, ok := decoded.(map[string]any); ok {
		if responseID, ok := document["PsyResponseID"].(string); ok && responseID != "" {
			headers["psyresponseid"] = responseID
			if headers["psyrequestid"] == "" {
				headers["psyrequestid"] = responseID
			}
		}
	}
	return Envelope{Headers: headers, Body: decoded, RawBody: append(json.RawMessage(nil), body...)}
}

func splitService(value string) (group, rpc, version string) {
	value = strings.TrimSpace(value)
	if index := strings.LastIndex(value, " v"); index >= 0 {
		version = strings.TrimSpace(value[index+1:])
		value = strings.TrimSpace(value[:index])
	}
	group, rpc, _ = strings.Cut(value, "/")
	return group, rpc, version
}

func relevantService(service string) bool {
	lower := strings.ToLower(service)
	for _, keyword := range []string{
		"product", "loadout", "inventory", "profile", "save", "equip", "playerproduct",
		"matchmaking", "reservation", "gameserver", "game server", "dsr", "relaytoserver",
	} {
		if strings.Contains(lower, keyword) {
			return true
		}
	}
	return false
}

func (t *Tracker) Handle(direction Direction, raw []byte) {
	at := time.Now()
	envelope := ParseEnvelope(raw)
	requestID := envelope.Headers["psyrequestid"]
	service := envelope.Headers["psyservice"]

	t.mu.Lock()
	var matchedRequest *pendingRequest
	if direction == ClientToServer && requestID != "" {
		t.pending[requestID] = pendingRequest{Service: service, At: at, Body: envelope.Body}
	}
	if direction == ServerToClient && service == "" {
		if pending, ok := t.pending[requestID]; ok {
			service = pending.Service
			copyPending := pending
			matchedRequest = &copyPending
		}
	} else if direction == ServerToClient {
		if pending, ok := t.pending[requestID]; ok {
			copyPending := pending
			matchedRequest = &copyPending
		}
	}

	observed := collectTrafficState(envelope.Body)
	trackedHit, discoveries := t.applyDiscoveries(observed)
	if !trackedHit {
		trackedHit = t.rawContainsTracked(raw)
	}
	relevant := relevantService(service) || trackedHit
	if relevant {
		t.rpcsSinceMarker++
		copyAt := at
		t.lastRelevantRPC = &copyAt
	}

	if direction == ServerToClient && relevantService(service) {
		t.updateServiceState(service, observed, matchedRequest, trackedHit, at)
	}
	if direction == ServerToClient && requestID != "" {
		delete(t.pending, requestID)
	}
	t.mu.Unlock()

	if !relevant {
		return
	}
	group, rpc, version := splitService(service)
	t.out.writeText(at, "%s | request=%s | service=%s | rpc=%s | version=%s", direction, requestID, group, rpc, version)
	if len(envelope.RawBody) > 0 {
		if pretty, err := json.MarshalIndent(envelope.Body, "", "  "); err == nil {
			t.out.writeText(at, "decoded body:\n%s", pretty)
		} else {
			t.out.writeText(at, "body (not JSON): %s", string(envelope.RawBody))
		}
	}
	for _, instance := range discoveries {
		t.out.writeText(at, "!!!!!!!! TRACKED PRODUCT %d INSTANCE DISCOVERED: %s !!!!!!!!", t.trackedProductID, instance)
	}
	if trackedHit {
		t.out.writeText(at, "!!!!!!!! TRACKED PRODUCT/INSTANCE OCCURRED IN THIS RPC !!!!!!!!")
	}
	t.out.writeJSON(map[string]any{
		"type": "rpc", "timestamp": at, "direction": direction, "requestId": requestID,
		"service": group, "rpc": rpc, "version": version, "body": envelope.Body,
		"trackedHit": trackedHit, "observed": observed,
	})
}

func (t *Tracker) applyDiscoveries(state TrafficState) (bool, []string) {
	hit := false
	var discoveries []string
	for _, product := range state.Products {
		if product.ProductID == t.trackedProductID {
			hit = true
			if product.InstanceID != "" {
				if _, exists := t.trackedInstances[product.InstanceID]; !exists {
					t.trackedInstances[product.InstanceID] = struct{}{}
					discoveries = append(discoveries, product.InstanceID)
				}
			}
		}
		if _, exists := t.trackedInstances[product.InstanceID]; exists && product.InstanceID != "" {
			hit = true
		}
	}
	for _, instance := range state.LoadoutInstances {
		if _, exists := t.trackedInstances[instance]; exists {
			hit = true
		}
	}
	return hit, discoveries
}

func (t *Tracker) rawContainsTracked(raw []byte) bool {
	if t.trackedProductID > 0 && bytes.Contains(raw, []byte(strconv.Itoa(t.trackedProductID))) {
		return true
	}
	for instance := range t.trackedInstances {
		if bytes.Contains(raw, []byte(instance)) {
			return true
		}
	}
	return false
}

func (t *Tracker) updateServiceState(service string, observed TrafficState, request *pendingRequest, trackedHit bool, at time.Time) {
	if strings.Contains(strings.ToLower(service), "getloadoutproducts") && !trackedHit && !t.requestTargetsTracked(request) {
		return
	}
	previous, hadPrevious := t.state[service]
	if observed.Products == nil {
		observed.Products = map[string]ProductRecord{}
	}
	t.state[service] = observed
	if !hadPrevious || !strings.Contains(strings.ToLower(service), "getloadoutproducts") {
		return
	}
	before := trackedProducts(previous, t.trackedProductID, t.trackedInstances)
	after := trackedProducts(observed, t.trackedProductID, t.trackedInstances)
	if len(before) > 0 && len(after) == 0 {
		t.out.writeText(at, "!!!!!!!! TRACKED PRODUCT DISAPPEARED FROM %s ProductData !!!!!!!!", service)
		t.out.writeJSON(map[string]any{"type": "tracked_product_disappeared", "timestamp": at, "service": service, "before": before, "after": after})
	}
}

func (t *Tracker) requestTargetsTracked(request *pendingRequest) bool {
	if request == nil {
		return false
	}
	state := collectTrafficState(request.Body)
	for _, instance := range state.LoadoutInstances {
		if _, ok := t.trackedInstances[instance]; ok {
			return true
		}
	}
	return false
}

func (t *Tracker) Mark(name string, visible *bool) Snapshot {
	at := time.Now()
	t.mu.Lock()
	snapshot := Snapshot{
		Name: name, At: at, Visible: visible, ByService: cloneState(t.state),
		RPCsSince: t.rpcsSinceMarker, LastRPCAt: t.lastRelevantRPC,
	}
	for instance := range t.trackedInstances {
		snapshot.InstanceID = append(snapshot.InstanceID, instance)
	}
	sort.Strings(snapshot.InstanceID)
	var previous *Snapshot
	if len(t.snapshots) > 0 {
		copyPrevious := t.snapshots[len(t.snapshots)-1]
		previous = &copyPrevious
	}
	previousVisibility := t.lastVisibility
	if visible != nil {
		value := *visible
		t.lastVisibility = &value
	}
	t.snapshots = append(t.snapshots, snapshot)
	t.rpcsSinceMarker = 0
	t.mu.Unlock()

	t.out.writeText(at, "========== MARKER %s | visible=%v | relevant RPCs since prior marker=%d ==========", name, boolLabel(visible), snapshot.RPCsSince)
	if snapshot.RPCsSince == 0 && previous != nil {
		t.out.writeText(at, "NO relevant PsyNet product/loadout traffic occurred between %s and %s", previous.Name, name)
	}
	if previousVisibility != nil && *previousVisibility && visible != nil && !*visible && snapshot.RPCsSince == 0 {
		t.out.writeText(at, "!!!!!!!! COSMETIC BECAME MISSING WITHOUT RELEVANT PSYNET TRAFFIC: investigate local runtime reconstruction !!!!!!!!")
	}
	if previous != nil {
		for _, line := range diffSnapshots(*previous, snapshot, t.trackedProductID, snapshot.InstanceID) {
			t.out.writeText(at, "STATE DIFF: %s", line)
		}
	}
	t.out.writeJSON(map[string]any{"type": "marker", "snapshot": snapshot})
	return snapshot
}

func (t *Tracker) Current() Snapshot {
	t.mu.Lock()
	defer t.mu.Unlock()
	return Snapshot{Name: "current", At: time.Now(), ByService: cloneState(t.state), RPCsSince: t.rpcsSinceMarker, LastRPCAt: t.lastRelevantRPC}
}

func collectTrafficState(value any) TrafficState {
	state := TrafficState{Products: make(map[string]ProductRecord)}
	playerSet := make(map[string]struct{})
	loadoutSet := make(map[string]struct{})
	var walk func(any, string)
	walk = func(node any, parentKey string) {
		switch current := node.(type) {
		case map[string]any:
			if productID, ok := intValue(current["ProductID"]); ok {
				record := ProductRecord{ProductID: productID}
				record.InstanceID, _ = stringValue(current["InstanceID"])
				record.SeriesID, _ = intValue(current["SeriesID"])
				record.Attributes = current["Attributes"]
				record.AddedTimestamp = current["AddedTimestamp"]
				record.UpdatedTimestamp = current["UpdatedTimestamp"]
				key := strconv.Itoa(record.ProductID) + "|" + record.InstanceID
				state.Products[key] = record
			}
			for key, child := range current {
				lower := strings.ToLower(key)
				if lower == "playerid" {
					if value, ok := stringValue(child); ok {
						playerSet[value] = struct{}{}
					}
				}
				walk(child, key)
			}
		case []any:
			if strings.Contains(strings.ToLower(parentKey), "loadout") {
				for _, child := range current {
					if value, ok := stringValue(child); ok {
						loadoutSet[value] = struct{}{}
					}
				}
			}
			for _, child := range current {
				walk(child, parentKey)
			}
		}
	}
	walk(value, "")
	for value := range playerSet {
		state.PlayerIDs = append(state.PlayerIDs, value)
	}
	for value := range loadoutSet {
		state.LoadoutInstances = append(state.LoadoutInstances, value)
	}
	sort.Strings(state.PlayerIDs)
	sort.Strings(state.LoadoutInstances)
	return state
}

func intValue(value any) (int, bool) {
	switch current := value.(type) {
	case float64:
		return int(current), true
	case json.Number:
		result, err := strconv.Atoi(current.String())
		return result, err == nil
	case string:
		result, err := strconv.Atoi(current)
		return result, err == nil
	default:
		return 0, false
	}
}

func stringValue(value any) (string, bool) {
	current, ok := value.(string)
	return current, ok && current != ""
}

func trackedProducts(state TrafficState, productID int, instances map[string]struct{}) map[string]ProductRecord {
	result := make(map[string]ProductRecord)
	for key, product := range state.Products {
		_, instanceMatch := instances[product.InstanceID]
		if product.ProductID == productID || (product.InstanceID != "" && instanceMatch) {
			result[key] = product
		}
	}
	return result
}

func cloneState(source map[string]TrafficState) map[string]TrafficState {
	data, _ := json.Marshal(source)
	var result map[string]TrafficState
	_ = json.Unmarshal(data, &result)
	return result
}

func diffSnapshots(before, after Snapshot, productID int, instances []string) []string {
	instanceSet := make(map[string]struct{}, len(instances))
	for _, instance := range instances {
		instanceSet[instance] = struct{}{}
	}
	services := make(map[string]struct{})
	for service := range before.ByService {
		services[service] = struct{}{}
	}
	for service := range after.ByService {
		services[service] = struct{}{}
	}
	var lines []string
	for service := range services {
		left := trackedProducts(before.ByService[service], productID, instanceSet)
		right := trackedProducts(after.ByService[service], productID, instanceSet)
		if len(left) > 0 && len(right) == 0 {
			lines = append(lines, fmt.Sprintf("%s: tracked product present before, missing after", service))
		} else if len(left) == 0 && len(right) > 0 {
			lines = append(lines, fmt.Sprintf("%s: tracked product missing before, present after", service))
		} else if !jsonEqual(left, right) {
			lines = append(lines, fmt.Sprintf("%s: tracked ProductData changed: before=%s after=%s", service, compactJSON(left), compactJSON(right)))
		}
	}
	if len(lines) == 0 {
		lines = append(lines, "no tracked ProductData change observed")
	}
	sort.Strings(lines)
	return lines
}

func jsonEqual(left, right any) bool { return compactJSON(left) == compactJSON(right) }
func compactJSON(value any) string   { data, _ := json.Marshal(value); return string(data) }
func boolLabel(value *bool) any {
	if value == nil {
		return "unknown"
	}
	return *value
}
