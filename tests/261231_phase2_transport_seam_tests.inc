// 261231_P2 Unit J (FIX-041 deep half): production HTTP transport seams.
// The test transports replace only send/receive below the real session gates.
// Install/uninstall is single-threaded; concurrent mixed use is unsupported.

#include "../src/google_translate.hpp"
#include "../src/openai_compatible_client.hpp"
#include "unicode_utils.hpp"  // 270102 E4-A: canonical Emebala_common header

#include <winhttp.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace phase2_transport_seam_test {

constexpr std::string_view kTestApiKey = "sk-unitj-transport-seam";

struct Reply {
    unsigned long status = 0;
    std::string headers;
    std::string body;
    bool transport_ok = true;
};

struct GoogleCapturedRequest {
    std::wstring host;
    std::wstring path;
    std::wstring method;
    std::wstring user_agent;
    std::wstring headers;
    std::string body;
    void* native_request = nullptr;
};

class GoogleRecorder {
public:
    ~GoogleRecorder() {
        emebalachat::GoogleTranslate::SetGoogleHttpTransportForTest(nullptr);
        active_ = nullptr;
    }

    void Install() {
        requests_.clear();
        replies_.clear();
        active_ = this;
        emebalachat::GoogleTranslate::SetGoogleHttpTransportForTest(&Send);
    }

    void Clear() {
        requests_.clear();
        replies_.clear();
    }

    void Queue(Reply reply) { replies_.push_back(std::move(reply)); }

    const std::vector<GoogleCapturedRequest>& requests() const {
        return requests_;
    }

    const std::deque<Reply>& replies() const { return replies_; }

    static bool Send(const emebalachat::GoogleHttpTransportRequest& request,
                     emebalachat::GoogleHttpTransportResponse& response) {
        if (active_ == nullptr) return false;
        active_->requests_.push_back({
            std::wstring(request.host), std::wstring(request.path),
            std::wstring(request.method), std::wstring(request.user_agent),
            std::wstring(request.headers), std::string(request.body), request.native_request});
        if (active_->replies_.empty()) {
            response.transport_ok = false;
            return false;
        }
        const Reply reply = active_->replies_.front();
        active_->replies_.pop_front();
        response.status = reply.status;
        response.headers = reply.headers;
        response.body = reply.body;
        response.transport_ok = reply.transport_ok;
        return reply.transport_ok;
    }

private:
    static inline GoogleRecorder* active_ = nullptr;
    std::vector<GoogleCapturedRequest> requests_;
    std::deque<Reply> replies_;
};

struct OpenAiCapturedRequest {
    bool https = false;
    std::wstring host;
    unsigned short port = 0;
    std::wstring method;
    std::wstring path;
    std::wstring user_agent;
    std::wstring headers;
    std::string body;
    void* native_request = nullptr;
};

class OpenAiRecorder {
public:
    ~OpenAiRecorder() {
        emebalachat::OpenAiCompatibleClient::SetHttpTransportForTest(nullptr);
        active_ = nullptr;
    }

    void Install() {
        requests_.clear();
        replies_.clear();
        active_ = this;
        emebalachat::OpenAiCompatibleClient::SetHttpTransportForTest(&Send);
    }

    void Clear() {
        requests_.clear();
        replies_.clear();
    }

    void Queue(Reply reply) { replies_.push_back(std::move(reply)); }

    const std::vector<OpenAiCapturedRequest>& requests() const {
        return requests_;
    }

    const std::deque<Reply>& replies() const { return replies_; }

    static bool Send(const emebalachat::OpenAiHttpTransportRequest& request,
                     emebalachat::OpenAiHttpTransportResponse& response) {
        if (active_ == nullptr) return false;
        active_->requests_.push_back({
            request.https, std::wstring(request.host), request.port,
            std::wstring(request.method), std::wstring(request.path),
            std::wstring(request.user_agent), std::wstring(request.headers),
            std::string(request.body), request.native_request});
        if (active_->replies_.empty()) {
            response.transport_ok = false;
            return false;
        }
        const Reply reply = active_->replies_.front();
        active_->replies_.pop_front();
        response.status = reply.status;
        response.headers = reply.headers;
        response.body = reply.body;
        response.transport_ok = reply.transport_ok;
        return reply.transport_ok;
    }

private:
    static inline OpenAiRecorder* active_ = nullptr;
    std::vector<OpenAiCapturedRequest> requests_;
    std::deque<Reply> replies_;
};

emebalachat::OpenAiConfig MakeConfig(const std::string& base_url, bool consent = true) {
    emebalachat::OpenAiConfig cfg;
    cfg.base_url = base_url;
    cfg.model = "unitj-model";
    std::string cleartext(kTestApiKey);
    TEST_CHECK(emebalachat::ProtectOpenAiApiKey(cleartext, cfg.api_key_dpapi),
               "FIX-041 deep: the fake API key can be DPAPI-protected");
    TEST_CHECK(emebalachat::OpenAiSha256Hex(kTestApiKey, cfg.api_key_sha256),
               "FIX-041 deep: the fake API key digest can be computed");
    cfg.http_consent_given = consent;
    if (consent) {
        const std::size_t scheme = base_url.find("://");
        const std::size_t path = base_url.find('/', scheme == std::string::npos ? 0 : scheme + 3);
        cfg.http_consent_origin = base_url.substr(0, path);
    }
    return cfg;
}

void CheckGoogleSeam() {
    using emebalachat::GoogleTranslate;
    GoogleRecorder recorder;
    recorder.Install();
    recorder.Queue({429, "Retry-After: 7\r\n", "{\"error\":\"rate-limited\"}", true});

    const std::wstring result = GoogleTranslate::Translate(L"안녕 세상", "KO", "EN");
    TEST_CHECK(result.empty(), "FIX-041 deep: Google 429 fails the translation closed");
    TEST_CHECK(recorder.requests().size() == 1,
               "FIX-041 deep: Google 429 suppresses the gtx fallback");
    TEST_CHECK(recorder.replies().empty(),
               "FIX-041 deep: the Google seam consumed the canned 429 response");
    if (recorder.requests().size() != 1) return;

    const auto& request = recorder.requests().front();
    const std::string path = "/translate_a/t?client=dict-chrome-ex&sl=ko&tl=en&q=" +
                             GoogleTranslate::UrlEncode(emebalachat::ToUtf8(L"안녕 세상"));
    TEST_CHECK(request.method == L"GET",
               "FIX-041 deep: Google transport method is GET");
    TEST_CHECK(request.host == L"clients5.google.com",
               "FIX-041 deep: Google primary host reaches the transport seam");
    TEST_CHECK(request.path == emebalachat::ToUtf16(path),
               "FIX-041 deep: Google request path preserves the encoded query bytes");
    TEST_CHECK(request.user_agent == GoogleTranslate::ChromeUserAgent(),
               "FIX-041 deep: Google primary transport carries the Chrome User-Agent");
    TEST_CHECK(request.headers == GoogleTranslate::ChromeAdditionalHeaders(),
               "FIX-041 deep: Google transport carries the Chrome header bytes");
    TEST_CHECK(request.body.empty(),
               "FIX-041 deep: Google GET transport body is empty");
    TEST_CHECK(request.native_request != nullptr,
               "FIX-041 deep: Google test transport runs after the real WinHTTP request gates");

    recorder.Clear();
    recorder.Queue({302, "Location: /must-not-follow\r\n", "", true});
    recorder.Queue({429, "Retry-After: 7\r\n", "{\"error\":\"rate-limited\"}", true});
    TEST_CHECK(GoogleTranslate::Translate(L"안녕 세상", "KO", "EN").empty(),
               "FIX-041 deep: Google 302 does not become a successful translation");
    TEST_CHECK(recorder.requests().size() == 2,
               "FIX-041 deep: Google 302 permits only the normal gtx endpoint attempt");
    if (recorder.requests().size() == 2) {
        TEST_CHECK(recorder.requests()[0].host == L"clients5.google.com" &&
                       recorder.requests()[1].host == L"translate.googleapis.com",
                   "FIX-041 deep: Google redirect Location never becomes a transport target");
        TEST_CHECK(recorder.requests()[0].path.find(L"/must-not-follow") == std::wstring::npos &&
                       recorder.requests()[1].path.find(L"/must-not-follow") == std::wstring::npos,
                   "FIX-041 deep: Google never requests the 302 Location path");
    }

    GoogleTranslate::SetGoogleHttpTransportForTest(nullptr);
    TEST_CHECK(GoogleTranslate::CurrentGoogleHttpTransportForTest() ==
                   GoogleTranslate::DefaultGoogleHttpTransportForTest(),
               "FIX-041 deep: uninstall restores Google's real WinHTTP transport");
}

void CheckOpenAiSeam() {
    using emebalachat::OpenAiCompatibleClient;
    OpenAiRecorder recorder;
    recorder.Install();
    const auto cfg = MakeConfig("https://api.openai.com/v1");
    const std::string error_body =
        "{\"error\":{\"message\":\"quota exceeded " + std::string(kTestApiKey) + "\"}}";
    recorder.Queue({429, "Retry-After: 7\r\n", error_body, true});

    std::string detail;
    const std::wstring result = OpenAiCompatibleClient::ChatCompletion(
        cfg, "Korean", "English", L"안녕 세상", &detail);
    TEST_CHECK(result.empty(), "FIX-041 deep: OpenAI 429 fails the chat closed");
    TEST_CHECK(detail == "HTTP 429: quota exceeded ***",
               "FIX-041 deep: OpenAI captures the non-200 body and masks the key");
    TEST_CHECK(detail.find(kTestApiKey) == std::string::npos,
               "FIX-041 deep: the API key never reaches the recorded error detail");
    TEST_CHECK(recorder.requests().size() == 1,
               "FIX-041 deep: OpenAI 429 is not retried");
    TEST_CHECK(recorder.replies().empty(),
               "FIX-041 deep: the OpenAI seam consumed the canned 429 response");
    if (recorder.requests().size() != 1) return;

    const auto& request = recorder.requests().front();
    const std::wstring expected_auth =
        L"Authorization: Bearer " + emebalachat::ToUtf16(std::string(kTestApiKey)) + L"\r\n";
    TEST_CHECK(request.method == L"POST",
               "FIX-041 deep: OpenAI transport method is POST");
    TEST_CHECK(request.path == L"/v1/chat/completions",
               "FIX-041 deep: OpenAI transport path is /v1/chat/completions");
    TEST_CHECK(request.host == L"api.openai.com" && request.port == 443 && request.https,
               "FIX-041 deep: OpenAI transport carries the HTTPS authority");
    TEST_CHECK(request.user_agent == L"EmebalaChat/1.0 (OpenAI-Compatible)",
               "FIX-041 deep: OpenAI transport carries the production User-Agent");
    TEST_CHECK(request.headers.find(L"Content-Type: application/json\r\n") == 0,
               "FIX-041 deep: OpenAI transport starts with the JSON content type");
    TEST_CHECK(request.headers.find(expected_auth) != std::wstring::npos,
               "FIX-041 deep: OpenAI forms Authorization: Bearer from the unprotected key");
    const std::string expected_body = emebalachat::BuildChatBody(
        cfg.model, emebalachat::BuildOpenAiSystemPrompt("Korean", "English"),
        emebalachat::ToUtf8(L"안녕 세상"), "", false, false, false, cfg.temperature);
    TEST_CHECK(request.body == expected_body,
               "FIX-041 deep: OpenAI transport body is the production chat body byte-for-byte");
    TEST_CHECK(request.native_request != nullptr,
               "FIX-041 deep: OpenAI test transport runs after the real WinHTTP request gates");

    recorder.Clear();
    recorder.Queue({302, "Location: https://example.invalid/stolen\r\n", "", true});
    TEST_CHECK(OpenAiCompatibleClient::ChatCompletion(
                   cfg, "Korean", "English", L"안녕 세상", &detail).empty(),
               "FIX-041 deep: OpenAI 302 fails closed");
    TEST_CHECK(recorder.requests().size() == 1,
               "FIX-041 deep: OpenAI never follows a 302 Location");

    auto no_consent = cfg;
    no_consent.base_url = "http://127.0.0.1:8080/v1";
    no_consent.http_consent_given = false;
    no_consent.http_consent_origin = "127.0.0.1:8080";
    recorder.Clear();
    TEST_CHECK(OpenAiCompatibleClient::ChatCompletion(
                   no_consent, "Korean", "English", L"안녕 세상", &detail).empty(),
               "FIX-041 deep: plaintext HTTP without consent fails closed");
    TEST_CHECK(recorder.requests().empty(),
               "FIX-041 deep: the consent refusal starts no transport");

    auto off_local = cfg;
    off_local.base_url = "http://192.168.1.20:8080/v1";
    off_local.http_consent_origin = "192.168.1.20:8080";
    recorder.Clear();
    TEST_CHECK(OpenAiCompatibleClient::ChatCompletion(
                   off_local, "Korean", "English", L"안녕 세상", &detail).empty(),
               "FIX-041 deep: off-local plaintext HTTP fails closed even with consent");
    TEST_CHECK(recorder.requests().empty(),
               "FIX-041 deep: the off-local refusal starts no transport");

    recorder.Clear();
    auto retry_cfg = cfg;
    retry_cfg.reasoning_effort = "high";
    recorder.Queue({400, "Retry-After: 1\r\n",
                    "{\"error\":{\"message\":\"unsupported reasoning_effort\"}}", true});
    recorder.Queue({200, "", "{\"choices\":[{\"message\":{\"content\":\"hello\"}}]}", true});
    const auto started = std::chrono::steady_clock::now();
    TEST_CHECK(OpenAiCompatibleClient::ChatCompletion(
                   retry_cfg, "Korean", "English", L"안녕 세상", &detail) == L"hello",
               "FIX-041 deep: OpenAI retries a rejected parameter and succeeds");
    const auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - started).count();
    TEST_CHECK(elapsed_ms >= 900,
               "FIX-041 deep: Retry-After reaches the production retry wait");
    TEST_CHECK(recorder.requests().size() == 2,
               "FIX-041 deep: the Retry-After response causes exactly one parameter retry");
    if (recorder.requests().size() == 2) {
        TEST_CHECK(recorder.requests()[0].body.find("\"reasoning_effort\":\"high\"") !=
                       std::string::npos &&
                       recorder.requests()[1].body.find("\"reasoning_effort\"") == std::string::npos,
                   "FIX-041 deep: the retried body drops only the rejected parameter");
    }

    OpenAiCompatibleClient::SetHttpTransportForTest(nullptr);
    TEST_CHECK(OpenAiCompatibleClient::CurrentHttpTransportForTest() ==
                   OpenAiCompatibleClient::DefaultHttpTransportForTest(),
               "FIX-041 deep: uninstall restores OpenAI's real WinHTTP transport");
}

// Winsock is loaded by name because this TU follows the legacy winsock.h include
// pulled in by windows.h. This is the same loopback pattern as phase2_ui_tests.
struct WinsockApi {
    HMODULE module = nullptr;
    int(__stdcall* startup)(unsigned short, void*) = nullptr;
    int(__stdcall* cleanup)(void) = nullptr;
    SOCKET(__stdcall* socket_)(int, int, int) = nullptr;
    int(__stdcall* bind_)(SOCKET, const struct sockaddr*, int) = nullptr;
    int(__stdcall* listen_)(SOCKET, int) = nullptr;
    SOCKET(__stdcall* accept_)(SOCKET, struct sockaddr*, int*) = nullptr;
    int(__stdcall* recv_)(SOCKET, char*, int, int) = nullptr;
    int(__stdcall* send_)(SOCKET, const char*, int, int) = nullptr;
    int(__stdcall* closesocket_)(SOCKET) = nullptr;
    int(__stdcall* getsockname_)(SOCKET, struct sockaddr*, int*) = nullptr;

    bool Load() {
        module = ::LoadLibraryExW(L"ws2_32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (module == nullptr) return false;
        startup = reinterpret_cast<int(__stdcall*)(unsigned short, void*)>(
            ::GetProcAddress(module, "WSAStartup"));
        cleanup = reinterpret_cast<int(__stdcall*)(void)>(
            ::GetProcAddress(module, "WSACleanup"));
        socket_ = reinterpret_cast<SOCKET(__stdcall*)(int, int, int)>(
            ::GetProcAddress(module, "socket"));
        bind_ = reinterpret_cast<int(__stdcall*)(SOCKET, const struct sockaddr*, int)>(
            ::GetProcAddress(module, "bind"));
        listen_ = reinterpret_cast<int(__stdcall*)(SOCKET, int)>(
            ::GetProcAddress(module, "listen"));
        accept_ = reinterpret_cast<SOCKET(__stdcall*)(SOCKET, struct sockaddr*, int*)>(
            ::GetProcAddress(module, "accept"));
        recv_ = reinterpret_cast<int(__stdcall*)(SOCKET, char*, int, int)>(
            ::GetProcAddress(module, "recv"));
        send_ = reinterpret_cast<int(__stdcall*)(SOCKET, const char*, int, int)>(
            ::GetProcAddress(module, "send"));
        closesocket_ = reinterpret_cast<int(__stdcall*)(SOCKET)>(
            ::GetProcAddress(module, "closesocket"));
        getsockname_ = reinterpret_cast<int(__stdcall*)(SOCKET, struct sockaddr*, int*)>(
            ::GetProcAddress(module, "getsockname"));
        return startup && cleanup && socket_ && bind_ && listen_ && accept_ && recv_ && send_ &&
               closesocket_ && getsockname_;
    }
};

unsigned short ToBe16(unsigned short value) {
    return static_cast<unsigned short>(((value & 0x00FFu) << 8) | ((value & 0xFF00u) >> 8));
}

unsigned long ToBe32(unsigned long value) {
    return ((value & 0x000000FFul) << 24) | ((value & 0x0000FF00ul) << 8) |
           ((value & 0x00FF0000ul) >> 8) | ((value & 0xFF000000ul) >> 24);
}

class LoopbackServer {
public:
    ~LoopbackServer() { Stop(); }

    bool Start() {
        if (!api_.Load()) return false;
        unsigned char wsa_data[512] = {};
        if (api_.startup(0x0202u, wsa_data) != 0) return false;
        started_ = true;
        listen_sock_ = api_.socket_(2, 1, 0);
        if (listen_sock_ == INVALID_SOCKET) {
            Stop();
            return false;
        }
        struct sockaddr_in addr;
        std::memset(&addr, 0, sizeof(addr));
        addr.sin_family = 2;
        addr.sin_port = 0;
        addr.sin_addr.s_addr = ToBe32(0x7F000001ul);
        if (api_.bind_(listen_sock_, reinterpret_cast<const struct sockaddr*>(&addr),
                       sizeof(addr)) != 0) {
            Stop();
            return false;
        }
        if (api_.listen_(listen_sock_, 4) != 0) {
            Stop();
            return false;
        }
        int len = sizeof(addr);
        if (api_.getsockname_(listen_sock_, reinterpret_cast<struct sockaddr*>(&addr), &len) != 0) {
            Stop();
            return false;
        }
        port_ = ToBe16(static_cast<unsigned short>(addr.sin_port));
        running_.store(true);
        thread_ = std::thread([this] { Serve(); });
        return true;
    }

    void Stop() {
        if (!started_) return;
        running_.store(false);
        if (listen_sock_ != INVALID_SOCKET) {
            api_.closesocket_(listen_sock_);
            listen_sock_ = INVALID_SOCKET;
        }
        if (thread_.joinable()) thread_.join();
        api_.cleanup();
        started_ = false;
    }

    unsigned short port() const { return port_; }

    void Queue(unsigned long status, const std::string& headers, const std::string& body) {
        std::lock_guard<std::mutex> lock(mu_);
        std::string raw = "HTTP/1.1 " + std::to_string(status) + " Test\r\n";
        raw += headers;
        raw += "Content-Length: " + std::to_string(body.size()) + "\r\n";
        raw += "Content-Type: application/json\r\nConnection: close\r\n\r\n";
        raw += body;
        responses_.push_back(std::move(raw));
    }

    std::size_t request_count() const {
        std::lock_guard<std::mutex> lock(mu_);
        return requests_.size();
    }

    std::string request(std::size_t index) const {
        std::lock_guard<std::mutex> lock(mu_);
        return index < requests_.size() ? requests_[index] : std::string();
    }

private:
    void Serve() {
        while (running_.load()) {
            SOCKET client = api_.accept_(listen_sock_, nullptr, nullptr);
            if (client == INVALID_SOCKET) break;
            std::string raw;
            char buffer[1024];
            while (raw.find("\r\n\r\n") == std::string::npos && raw.size() < 65536u) {
                const int count = api_.recv_(client, buffer, sizeof(buffer), 0);
                if (count <= 0) break;
                raw.append(buffer, static_cast<std::size_t>(count));
            }
            std::string response;
            {
                std::lock_guard<std::mutex> lock(mu_);
                requests_.push_back(raw);
                if (!responses_.empty()) {
                    response = responses_.front();
                    responses_.erase(responses_.begin());
                } else {
                    response = "HTTP/1.1 500 Empty\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
                }
            }
            std::size_t sent = 0;
            while (sent < response.size()) {
                const int count = api_.send_(client, response.data() + sent,
                                             static_cast<int>(response.size() - sent), 0);
                if (count <= 0) break;
                sent += static_cast<std::size_t>(count);
            }
            api_.closesocket_(client);
        }
    }

    WinsockApi api_;
    bool started_ = false;
    SOCKET listen_sock_ = INVALID_SOCKET;
    unsigned short port_ = 0;
    std::atomic<bool> running_{false};
    std::thread thread_;
    mutable std::mutex mu_;
    std::vector<std::string> requests_;
    std::deque<std::string> responses_;
};

void CheckRealWinHttpLoopback() {
    using emebalachat::OpenAiCompatibleClient;
    TEST_CHECK(OpenAiCompatibleClient::DefaultHttpTransportForTest() != nullptr,
               "FIX-041 deep: the production OpenAI default transport is non-null");
    TEST_CHECK(emebalachat::GoogleTranslate::DefaultGoogleHttpTransportForTest() != nullptr,
               "FIX-041 deep: the production Google default transport is non-null");
    TEST_CHECK(OpenAiCompatibleClient::CurrentHttpTransportForTest() ==
                   OpenAiCompatibleClient::DefaultHttpTransportForTest(),
               "FIX-041 deep: OpenAI is on the real transport before the loopback run");
    TEST_CHECK(emebalachat::GoogleTranslate::CurrentGoogleHttpTransportForTest() ==
                   emebalachat::GoogleTranslate::DefaultGoogleHttpTransportForTest(),
               "FIX-041 deep: Google is on the real transport before the loopback run");

    LoopbackServer server;
    TEST_CHECK(server.Start(), "FIX-041 deep: the real WinHTTP loopback listener starts");
    if (!server.port()) return;

    const std::string authority = "127.0.0.1:" + std::to_string(server.port());
    auto cfg = MakeConfig("http://" + authority + "/v1");
    cfg.http_consent_origin = authority;

    server.Queue(200, "", "{\"data\":[{\"id\":\"loopback-model\"}]}");
    const auto models = OpenAiCompatibleClient::ListModels(cfg);
    TEST_CHECK(models.size() == 1 && models.front() == "loopback-model",
               "FIX-041 deep: real WinHTTP GET parses the loopback model list");
    TEST_CHECK(server.request_count() == 1,
               "FIX-041 deep: real WinHTTP GET makes one loopback exchange");
    const std::string get_request = server.request(0);
    TEST_CHECK(get_request.find("GET /v1/models HTTP/1.1\r\n") == 0,
               "FIX-041 deep: real WinHTTP emits GET <path> HTTP/1.1");
    TEST_CHECK(get_request.find("\r\nHost: " + authority + "\r\n") != std::string::npos,
               "FIX-041 deep: real WinHTTP emits the loopback Host header");
    TEST_CHECK(get_request.find("\r\nUser-Agent: EmebalaChat/1.0 (OpenAI-Compatible)\r\n") !=
                   std::string::npos,
               "FIX-041 deep: real WinHTTP emits the production User-Agent");
    const std::string auth_line = "\r\nAuthorization: Bearer " + std::string(kTestApiKey) + "\r\n";
    TEST_CHECK(get_request.find(auth_line) != std::string::npos,
               "FIX-041 deep: real WinHTTP emits the Bearer authorization header");

    server.Queue(302, "Location: http://" + authority + "/redirected\r\n", "");
    TEST_CHECK(OpenAiCompatibleClient::ListModels(cfg).empty(),
               "FIX-041 deep: real WinHTTP returns the 302 to the caller");
    TEST_CHECK(server.request_count() == 2,
               "FIX-041 deep: real WinHTTP never follows the 302 Location");
    TEST_CHECK(server.request(1).find("/redirected") == std::string::npos,
               "FIX-041 deep: the real redirect target received no request");

    server.Queue(429, "Retry-After: 7\r\n",
                 "{\"error\":{\"message\":\"loopback quota\"}}");
    std::string detail;
    TEST_CHECK(OpenAiCompatibleClient::ChatCompletion(
                   cfg, "Korean", "English", L"안녕 세상", &detail).empty(),
               "FIX-041 deep: real WinHTTP POST handles the loopback 429");
    TEST_CHECK(detail == "HTTP 429: loopback quota",
               "FIX-041 deep: real WinHTTP captures the non-200 response body");
    TEST_CHECK(server.request_count() == 3,
               "FIX-041 deep: real WinHTTP 429 is not retried");
    const std::string post_request = server.request(2);
    TEST_CHECK(post_request.find("POST /v1/chat/completions HTTP/1.1\r\n") == 0,
               "FIX-041 deep: real WinHTTP emits POST <path> HTTP/1.1");
    TEST_CHECK(post_request.find("\r\nHost: " + authority + "\r\n") != std::string::npos,
               "FIX-041 deep: real WinHTTP POST emits the loopback Host header");
    TEST_CHECK(post_request.find(auth_line) != std::string::npos,
               "FIX-041 deep: real WinHTTP POST emits the Bearer authorization header");

    server.Stop();
    TEST_CHECK(OpenAiCompatibleClient::CurrentHttpTransportForTest() ==
                   OpenAiCompatibleClient::DefaultHttpTransportForTest(),
               "FIX-041 deep: the real OpenAI transport remains installed after the loopback run");
}

} // namespace phase2_transport_seam_test

void Test261231Phase2TransportSeam() {
    std::cout << "[RUN] Testing 261231_P2 production transport seams (FIX-041 deep)..."
              << std::endl;
    const int failures_before = g_failed_count;

    phase2_transport_seam_test::CheckGoogleSeam();
    phase2_transport_seam_test::CheckOpenAiSeam();
    phase2_transport_seam_test::CheckRealWinHttpLoopback();

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 261231_P2 production transport seam suite passed." << std::endl;
    } else {
        std::cout << "[FAIL] 261231_P2 production transport seam suite: "
                  << (g_failed_count - failures_before) << " check(s) failed." << std::endl;
    }
}
