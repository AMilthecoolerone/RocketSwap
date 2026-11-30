package main

import (
	"bytes"
	"encoding/json"
	"fmt"
	"math/big"
	"os"
	"strings"
	"sync"
)

// PendingProduct is written by the save-data helper. The same instance ID is
// used in the local DBE object and in the proxied PsyNet delivery.
type PendingProduct struct {
	ProductID        int              `json:"ProductID"`
	InstanceID       string           `json:"InstanceID"`
	Attributes       []map[string]any `json:"Attributes"`
	SeriesID         int              `json:"SeriesID"`
	AddedTimestamp   int64            `json:"AddedTimestamp"`
	UpdatedTimestamp int64            `json:"UpdatedTimestamp"`
}

type ProductInjector struct {
	mu        sync.Mutex
	path      string
	registry  string
	pending   map[string]string
	requests  map[string]Envelope
	delivered bool
}

func NewProductInjector(path, registry string) *ProductInjector {
	return &ProductInjector{
		path: path, registry: registry,
		pending: make(map[string]string), requests: make(map[string]Envelope),
	}
}

func (i *ProductInjector) ObserveRequest(raw []byte) {
	envelope := ParseEnvelope(raw)
	requestID := envelope.Headers["psyrequestid"]
	service := envelope.Headers["psyservice"]
	if requestID == "" || service == "" {
		return
	}
	i.mu.Lock()
	i.pending[requestID] = service
	i.requests[requestID] = envelope
	i.mu.Unlock()
}

func (i *ProductInjector) MutateResponse(raw []byte) ([]byte, bool, error) {
	i.mu.Lock()
	defer i.mu.Unlock()
	envelope := ParseEnvelope(raw)
	requestID := envelope.Headers["psyrequestid"]
	service := envelope.Headers["psyservice"]
	if service == "" {
		service = i.pending[requestID]
	}
	request := i.requests[requestID]
	delete(i.pending, requestID)
	delete(i.requests, requestID)
	service = strings.TrimSpace(service)
	isInventory := strings.EqualFold(service, "Products/GetPlayerProducts v2")
	isLoadout := strings.EqualFold(service, "Products/GetLoadoutProducts v2")
	isEntitlement := strings.EqualFold(service, "Products/CrossEntitlement/GetProductStatus v1")
	if !isInventory && !isLoadout && !isEntitlement {
		return raw, false, nil
	}
	products, err := i.loadProducts()
	if err != nil {
		return raw, false, err
	}
	if isLoadout {
		products = filterProducts(products, collectInstanceIDs(request.Body))
	}
	if len(products) == 0 {
		return raw, false, nil
	}
	var document map[string]any
	if err := json.Unmarshal(envelope.RawBody, &document); err != nil {
		return raw, false, fmt.Errorf("decode product response: %w", err)
	}
	result, ok := document["Result"].(map[string]any)
	if !ok {
		return raw, false, nil
	}
	if isEntitlement {
		changed := injectCrossEntitlementStatus(result, products)
		if !changed {
			return raw, false, nil
		}
		body, err := json.Marshal(document)
		if err != nil {
			return raw, false, err
		}
		mutated := replaceEnvelopeBody(raw, body)
		mutated = replaceEnvelopeHeader(mutated, "PsySig", signResponse(envelope.Headers["psytime"], body))
		return mutated, true, nil
	}
	productData := make([]any, 0)
	if value, exists := result["ProductData"]; exists && value != nil {
		var ok bool
		productData, ok = value.([]any)
		if !ok {
			return raw, false, nil
		}
	}
	existing := make(map[string]bool)
	for _, value := range productData {
		if record, ok := value.(map[string]any); ok {
			existing[fmt.Sprint(record["InstanceID"])] = true
		}
	}
	changed := false
	for _, product := range products {
		if existing[product.InstanceID] {
			continue
		}
		encodedProduct, _ := json.Marshal(product)
		var record any
		_ = json.Unmarshal(encodedProduct, &record)
		productData = append(productData, record)
		changed = true
	}
	if !changed {
		return raw, false, nil
	}
	result["ProductData"] = productData
	body, err := json.Marshal(document)
	if err != nil {
		return raw, false, err
	}
	mutated := replaceEnvelopeBody(raw, body)
	mutated = replaceEnvelopeHeader(mutated, "PsySig", signResponse(envelope.Headers["psytime"], body))
	if isInventory && i.path != "" && !i.delivered {
		i.delivered = true
		if err := os.Remove(i.path); err != nil && !os.IsNotExist(err) {
			return nil, false, fmt.Errorf("consume pending product: %w", err)
		}
	}
	return mutated, true, nil
}

func injectCrossEntitlementStatus(result map[string]any, products []PendingProduct) bool {
	spawned := make(map[int]bool, len(products))
	for _, product := range products {
		if product.ProductID > 0 {
			spawned[product.ProductID] = true
		}
	}
	if len(spawned) == 0 {
		return false
	}

	changed := false
	crossEntitled, _ := result["CrossEntitledProductIDs"].([]any)
	existing := make(map[int]bool)
	for _, value := range crossEntitled {
		if id, ok := numericProductID(value); ok {
			existing[id] = true
		}
	}
	for id := range spawned {
		if !existing[id] {
			crossEntitled = append(crossEntitled, id)
			changed = true
		}
	}
	result["CrossEntitledProductIDs"] = crossEntitled

	if locked, ok := result["LockedProductIDs"].([]any); ok {
		filtered := make([]any, 0, len(locked))
		for _, value := range locked {
			if id, found := numericProductID(value); found && spawned[id] {
				changed = true
				continue
			}
			filtered = append(filtered, value)
		}
		result["LockedProductIDs"] = filtered
	}
	return changed
}

func numericProductID(value any) (int, bool) {
	switch typed := value.(type) {
	case float64:
		return int(typed), true
	case json.Number:
		var id int
		_, err := fmt.Sscan(typed.String(), &id)
		return id, err == nil
	case int:
		return typed, true
	case string:
		var id int
		_, err := fmt.Sscan(typed, &id)
		return id, err == nil
	case map[string]any:
		for _, key := range []string{"ProductID", "ProductId", "ID", "Id"} {
			if nested, exists := typed[key]; exists {
				return numericProductID(nested)
			}
		}
	}
	return 0, false
}

func (i *ProductInjector) loadProducts() ([]PendingProduct, error) {
	byInstance := make(map[string]PendingProduct)
	pendingLoaded := false
	load := func(path string, many bool) error {
		if path == "" {
			return nil
		}
		raw, err := os.ReadFile(path)
		if err != nil {
			if os.IsNotExist(err) {
				return nil
			}
			return err
		}
		if many {
			var values []PendingProduct
			if err := json.Unmarshal(raw, &values); err != nil {
				return err
			}
			for _, value := range values {
				value.InstanceID = normalizeInstanceID(value.InstanceID)
				if value.ProductID > 0 && value.InstanceID != "" {
					byInstance[value.InstanceID] = value
				}
			}
		} else {
			var value PendingProduct
			if err := json.Unmarshal(raw, &value); err != nil {
				return err
			}
			value.InstanceID = normalizeInstanceID(value.InstanceID)
			if value.ProductID > 0 && value.InstanceID != "" {
				byInstance[value.InstanceID] = value
				pendingLoaded = true
			}
		}
		return nil
	}
	if err := load(i.registry, true); err != nil {
		return nil, fmt.Errorf("read local product registry: %w", err)
	}
	if err := load(i.path, false); err != nil {
		return nil, fmt.Errorf("read pending product: %w", err)
	}
	values := make([]PendingProduct, 0, len(byInstance))
	for _, value := range byInstance {
		values = append(values, value)
	}
	if pendingLoaded && i.registry != "" {
		encoded, err := json.Marshal(values)
		if err != nil {
			return nil, fmt.Errorf("encode local product registry: %w", err)
		}
		staged := i.registry + ".stage"
		if err := os.WriteFile(staged, encoded, 0o600); err != nil {
			return nil, fmt.Errorf("stage local product registry: %w", err)
		}
		if err := os.Rename(staged, i.registry); err != nil {
			_ = os.Remove(i.registry)
			if retry := os.Rename(staged, i.registry); retry != nil {
				return nil, fmt.Errorf("save local product registry: %w", retry)
			}
		}
	}
	return values, nil
}

func normalizeInstanceID(value string) string {
	value = strings.ToLower(strings.ReplaceAll(strings.TrimSpace(value), "-", ""))
	if len(value) == 32 {
		validHex := true
		for _, ch := range value {
			if !((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f')) {
				validHex = false
				break
			}
		}
		if validHex {
			return value
		}
	}
	// Migrate registries produced by older save helpers, which stored the
	// unsigned 128-bit instance as decimal text.
	integer, ok := new(big.Int).SetString(value, 10)
	if ok && integer.Sign() >= 0 && integer.BitLen() <= 128 {
		return fmt.Sprintf("%032x", integer)
	}
	return value
}

func collectInstanceIDs(body any) map[string]bool {
	result := make(map[string]bool)
	var visit func(any)
	visit = func(value any) {
		switch typed := value.(type) {
		case map[string]any:
			for key, child := range typed {
				if strings.EqualFold(key, "InstanceID") {
					result[normalizeInstanceID(fmt.Sprint(child))] = true
				}
				visit(child)
			}
		case []any:
			for _, child := range typed {
				visit(child)
			}
		case string:
			if len(typed) >= 16 {
				result[normalizeInstanceID(typed)] = true
			}
		}
	}
	visit(body)
	return result
}

func filterProducts(products []PendingProduct, requested map[string]bool) []PendingProduct {
	filtered := make([]PendingProduct, 0, len(products))
	for _, product := range products {
		if requested[normalizeInstanceID(product.InstanceID)] {
			filtered = append(filtered, product)
		}
	}
	return filtered
}

func replaceEnvelopeBody(raw, body []byte) []byte {
	if marker := bytes.Index(raw, []byte("\r\n\r\n")); marker >= 0 {
		return append(append(append([]byte(nil), raw[:marker+4]...), body...), raw[len(raw):]...)
	}
	if marker := bytes.Index(raw, []byte("\n\n")); marker >= 0 {
		return append(append([]byte(nil), raw[:marker+2]...), body...)
	}
	return body
}

func replaceEnvelopeHeader(raw []byte, name, value string) []byte {
	separator := []byte("\r\n\r\n")
	marker := bytes.Index(raw, separator)
	if marker < 0 {
		return raw
	}
	head := strings.Split(string(raw[:marker]), "\r\n")
	found := false
	for index, line := range head {
		key, _, ok := strings.Cut(line, ":")
		if ok && strings.EqualFold(strings.TrimSpace(key), name) {
			head[index] = name + ": " + value
			found = true
		}
	}
	if !found {
		head = append(head, name+": "+value)
	}
	return append(append([]byte(strings.Join(head, "\r\n")+"\r\n\r\n"), raw[marker+4:]...), []byte{}...)
}
