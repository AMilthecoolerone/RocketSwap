package main

import (
	"bytes"
	"crypto/hmac"
	"crypto/sha256"
	"crypto/tls"
	"encoding/base64"
	"encoding/json"
	"flag"
	"fmt"
	"io"
	"log"
	"net/http"
	"net/http/httputil"
	"net/url"
	"os"
	"path/filepath"
	"strconv"
	"strings"
	"time"

	"github.com/gorilla/websocket"
)

const responseSigningKey = "3b932153785842ac927744b292e40e52"

var upgrader = websocket.Upgrader{CheckOrigin: func(*http.Request) bool { return true }}

func main() {
	trackedProduct := flag.Int("tracked-product", 0, "Rocket League ProductID to highlight")
	listenAddress := flag.String("listen", ":443", "local HTTPS/WSS listen address")
	controlAddress := flag.String("control", "127.0.0.1:8877", "local marker/status HTTP address")
	certificate := flag.String("cert", "server.crt", "local TLS certificate")
	privateKey := flag.String("key", "server.key", "local TLS private key")
	logDirectory := flag.String("log-dir", "logs", "diagnostic log directory")
	upstreamHTTP := flag.String("upstream-http", "https://api.rlpp.psynet.gg", "official PsyNet HTTP origin")
	upstreamWS := flag.String("upstream-ws", "wss://ws.rlpp.psynet.gg/ws/gc2", "official PsyNet WebSocket URL")
	localWSURL := flag.String("local-ws-url", "wss://127.0.0.1/ws", "WebSocket URL inserted into AuthPlayer response")
	pendingProduct := flag.String("pending-product", "", "one-shot local product JSON written by RocketSwap")
	productRegistry := flag.String("product-registry", "", "persistent local product registry written by RocketSwap")
	plainHTTP := flag.Bool("plain-http", false, "serve local HTTP/WebSocket without TLS")
	flag.Parse()

	if *trackedProduct <= 0 {
		log.Fatal("-tracked-product must be a positive ProductID")
	}
	if err := os.MkdirAll(*logDirectory, 0o755); err != nil {
		log.Fatal(err)
	}
	stamp := time.Now().Format("20060102-150405")
	textFile := mustCreate(filepath.Join(*logDirectory, "psynet-"+stamp+".log"))
	defer textFile.Close()
	jsonFile := mustCreate(filepath.Join(*logDirectory, "psynet-"+stamp+".jsonl"))
	defer jsonFile.Close()
	textOutput := io.MultiWriter(os.Stdout, textFile)
	tracker := NewTracker(*trackedProduct, textOutput, jsonFile)
	injector := NewProductInjector(*pendingProduct, *productRegistry)

	target, err := url.Parse(*upstreamHTTP)
	if err != nil {
		log.Fatal(err)
	}
	wsTarget, err := url.Parse(*upstreamWS)
	if err != nil {
		log.Fatal(err)
	}

	proxy := &httputil.ReverseProxy{
		Director: func(request *http.Request) {
			// Rocket League's HTTP v2 client identifies the service in the URL
			// (for example /rpc/Auth/AuthPlayer/v2) and does not consistently send
			// PsyService.  Preserve a normalized value so request observation,
			// response injection, and AuthPlayer's WebSocket redirect all run.
			if request.Header.Get("PsyService") == "" {
				if service := serviceFromRPCPath(request.URL.Path); service != "" {
					request.Header.Set("PsyService", service)
				}
			}
			request.URL.Scheme, request.URL.Host, request.Host = target.Scheme, target.Host, target.Host
			if request.Body != nil && request.Method != http.MethodGet && request.Method != http.MethodHead {
				body, _ := io.ReadAll(request.Body)
				request.Body = io.NopCloser(bytes.NewReader(body))
				service := request.Header.Get("PsyService")
				fakeRequest := append([]byte("PsyService: "+service+"\r\nPsyRequestID: "+request.Header.Get("PsyRequestID")+"\r\n\r\n"), body...)
				injector.ObserveRequest(fakeRequest)
				if relevantService(service) || bytes.Contains(body, []byte(strconv.Itoa(*trackedProduct))) {
					tracker.Handle(ClientToServer, fakeRequest)
				}
			}
		},
		Transport: &http.Transport{TLSClientConfig: &tls.Config{MinVersion: tls.VersionTLS12}},
		ModifyResponse: func(response *http.Response) error {
			body, err := io.ReadAll(response.Body)
			if err != nil {
				return err
			}
			_ = response.Body.Close()
			service := response.Request.Header.Get("PsyService")
			if strings.Contains(strings.ToLower(service), "auth/authplayer") {
				body, err = rewriteWebSocketURL(body, *localWSURL)
				if err != nil {
					return err
				}
				response.Header.Set("PsySig", signResponse(response.Header.Get("PsyTime"), body))
			}
			fakeResponse := append([]byte("PsyService: "+service+"\r\nPsyRequestID: "+response.Request.Header.Get("PsyRequestID")+"\r\nPsyTime: "+response.Header.Get("PsyTime")+"\r\nPsySig: "+response.Header.Get("PsySig")+"\r\n\r\n"), body...)
			if mutated, changed, mutateErr := injector.MutateResponse(fakeResponse); mutateErr != nil {
				return mutateErr
			} else if changed {
				parsed := ParseEnvelope(mutated)
				body = parsed.RawBody
				response.Header.Set("PsySig", parsed.Headers["psysig"])
				fmt.Fprintln(textOutput, "Injected pending local product into Products/GetPlayerProducts")
			}
			if relevantService(service) || bytes.Contains(body, []byte(strconv.Itoa(*trackedProduct))) {
				fake := append([]byte("PsyService: "+service+"\r\nPsyRequestID: "+response.Request.Header.Get("PsyRequestID")+"\r\n\r\n"), body...)
				tracker.Handle(ServerToClient, fake)
			}
			response.Body = io.NopCloser(bytes.NewReader(body))
			response.ContentLength = int64(len(body))
			response.Header.Set("Content-Length", strconv.Itoa(len(body)))
			return nil
		},
	}

	mux := http.NewServeMux()
	mux.Handle("/", proxy)
	webSocketHandler := func(writer http.ResponseWriter, request *http.Request) {
		proxyWebSocket(writer, request, wsTarget, tracker, injector, textOutput)
	}
	mux.HandleFunc("/ws", webSocketHandler)
	mux.HandleFunc("/ws/", webSocketHandler)
	startControlServer(*controlAddress, tracker)

	fmt.Fprintf(textOutput, "PsyNet diagnostic proxy starting; tracked ProductID=%d\n", *trackedProduct)
	fmt.Fprintf(textOutput, "Marker API: http://%s/mark?event=before_match&visible=true\n", *controlAddress)
	server := &http.Server{Addr: *listenAddress, Handler: mux, ReadHeaderTimeout: 15 * time.Second}
	if *plainHTTP {
		log.Fatal(server.ListenAndServe())
	}
	log.Fatal(server.ListenAndServeTLS(*certificate, *privateKey))
}

func serviceFromRPCPath(path string) string {
	path = strings.TrimSpace(path)
	if query := strings.IndexByte(path, '?'); query >= 0 {
		path = path[:query]
	}
	path = strings.Trim(path, "/")
	if len(path) < 4 || !strings.EqualFold(path[:4], "rpc/") {
		return ""
	}
	service := path[4:]
	parts := strings.Split(service, "/")
	if len(parts) < 3 {
		return ""
	}
	version := parts[len(parts)-1]
	if len(version) < 2 || (version[0] != 'v' && version[0] != 'V') {
		return ""
	}
	for _, digit := range version[1:] {
		if digit < '0' || digit > '9' {
			return ""
		}
	}
	return strings.Join(parts[:len(parts)-1], "/") + " " + strings.ToLower(version)
}

func proxyWebSocket(writer http.ResponseWriter, request *http.Request, target *url.URL, tracker *Tracker, injector *ProductInjector, textOutput io.Writer) {
	client, err := upgrader.Upgrade(writer, request, nil)
	if err != nil {
		log.Printf("client WebSocket upgrade: %v", err)
		return
	}
	defer client.Close()

	headers := make(http.Header)
	for _, name := range []string{"PsyBuildID", "User-Agent", "PsyEnvironment", "PsyToken", "PsySessionID", "FeatureSet"} {
		if value := request.Header.Get(name); value != "" {
			headers.Set(name, value)
		}
	}
	dialer := websocket.Dialer{HandshakeTimeout: 15 * time.Second, TLSClientConfig: &tls.Config{MinVersion: tls.VersionTLS12}}
	server, response, err := dialer.Dial(target.String(), headers)
	if err != nil {
		if response != nil {
			log.Printf("upstream WebSocket status: %s", response.Status)
		}
		log.Printf("upstream WebSocket dial: %v", err)
		return
	}
	defer server.Close()

	done := make(chan error, 2)
	go relayWebSocket(ServerToClient, server, client, tracker, injector, textOutput, done)
	go relayWebSocket(ClientToServer, client, server, tracker, injector, textOutput, done)
	<-done
}

func relayWebSocket(direction Direction, source, destination *websocket.Conn, tracker *Tracker, injector *ProductInjector, textOutput io.Writer, done chan<- error) {
	for {
		messageType, message, err := source.ReadMessage()
		if err != nil {
			done <- err
			return
		}
		if direction == ClientToServer {
			injector.ObserveRequest(message)
		} else if mutated, changed, mutateErr := injector.MutateResponse(message); mutateErr != nil {
			// A cosmetic mutation must never tear down Rocket League's PsyNet
			// session. Keep the original response flowing and leave an actionable
			// local diagnostic for the next capture.
			fmt.Fprintf(textOutput, "Product response mutation skipped: %v\n", mutateErr)
		} else if changed {
			message = mutated
			fmt.Fprintln(textOutput, "Injected spawned local product state into live WebSocket response")
		}
		tracker.Handle(direction, message)
		if err := destination.WriteMessage(messageType, message); err != nil {
			done <- err
			return
		}
	}
}

func startControlServer(address string, tracker *Tracker) {
	mux := http.NewServeMux()
	mux.HandleFunc("/health", func(writer http.ResponseWriter, _ *http.Request) { _, _ = io.WriteString(writer, "ok\n") })
	mux.HandleFunc("/state", func(writer http.ResponseWriter, _ *http.Request) { writeJSON(writer, tracker.Current()) })
	mux.HandleFunc("/mark", func(writer http.ResponseWriter, request *http.Request) {
		name := strings.TrimSpace(request.URL.Query().Get("event"))
		if name == "" {
			http.Error(writer, "event is required", http.StatusBadRequest)
			return
		}
		var visible *bool
		if raw := request.URL.Query().Get("visible"); raw != "" {
			value, err := strconv.ParseBool(raw)
			if err != nil {
				http.Error(writer, "visible must be true or false", http.StatusBadRequest)
				return
			}
			visible = &value
		}
		writeJSON(writer, tracker.Mark(name, visible))
	})
	go func() {
		if err := http.ListenAndServe(address, mux); err != nil {
			log.Printf("control server: %v", err)
		}
	}()
}

func rewriteWebSocketURL(body []byte, localURL string) ([]byte, error) {
	var document map[string]any
	if err := json.Unmarshal(body, &document); err != nil {
		return nil, fmt.Errorf("decode AuthPlayer response: %w", err)
	}
	result, ok := document["Result"].(map[string]any)
	if !ok {
		return body, nil
	}
	result["PerConURLv2"] = localURL
	return json.Marshal(document)
}

func signResponse(psyTime string, body []byte) string {
	digest := hmac.New(sha256.New, []byte(responseSigningKey))
	_, _ = digest.Write([]byte(psyTime + "-"))
	_, _ = digest.Write(body)
	return base64.StdEncoding.EncodeToString(digest.Sum(nil))
}

func mustCreate(path string) *os.File {
	file, err := os.Create(path)
	if err != nil {
		log.Fatal(err)
	}
	return file
}
func writeJSON(writer http.ResponseWriter, value any) {
	writer.Header().Set("Content-Type", "application/json")
	_ = json.NewEncoder(writer).Encode(value)
}
