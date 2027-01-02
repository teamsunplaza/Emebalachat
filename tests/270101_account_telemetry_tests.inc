// ---------------------------------------------------------------------------
// 270101_account_telemetry_tests.inc — 270101 W1R-F-03 / F-05 / SEC-11
// Portal URL character/cap rules plus source pins for the telemetry request
// options and AccountManager shutdown ordering. These checks use no network
// and never shut down the singleton manager.
// ---------------------------------------------------------------------------

#include "account_manager.hpp"

#include <string>
#include <string_view>

namespace account_telemetry_tests {

std::string LoadAccountTelemetrySource(const wchar_t* relative_path) {
    std::string source;
    if (!ReadRepoSrc(relative_path, source)) return std::string{};
    return source;
}

void TestAccountTelemetryPortalUrlAllowed() {
    std::cout << "[RUN] Testing 270101 account telemetry portal URL rules..."
              << std::endl;
    const int failures_before = g_failed_count;
    constexpr std::string_view prefix = "https://api.emebala.org/";

    TEST_CHECK(emebalachat::account::AccountManager::PortalUrlAllowed(
                   "https://api.emebala.org/account?token=abc&next=%2Fsettings"),
               "270101 W1R-SEC-11: a normal portal URL passes");

    const char* const rejected_suffixes[] = {
        "account\"", "account'", "account portal", "account\tportal",
        "account\rportal", "account\nportal", "account<portal>",
        "account\\portal", "account`portal"};
    for (const char* suffix : rejected_suffixes) {
        const std::string url = std::string(prefix) + suffix;
        TEST_CHECK(!emebalachat::account::AccountManager::PortalUrlAllowed(url),
                   "270101 W1R-SEC-11: a shell-delimiter character is rejected");
    }

    for (unsigned int value = 0; value <= 0x20; ++value) {
        const std::string url =
            std::string(prefix) + static_cast<char>(value);
        TEST_CHECK(!emebalachat::account::AccountManager::PortalUrlAllowed(url),
                   "270101 W1R-SEC-11: every control/space byte is rejected");
    }

    const unsigned char non_ascii_or_del[] = {0x7F, 0x80, 0xFF};
    for (const unsigned char value : non_ascii_or_del) {
        const std::string url =
            std::string(prefix) + static_cast<char>(value);
        TEST_CHECK(!emebalachat::account::AccountManager::PortalUrlAllowed(url),
                   "270101 W1R-SEC-11: DEL and non-ASCII bytes are rejected");
    }

    std::string at_cap(prefix);
    at_cap.append(2048 - at_cap.size(), 'a');
    TEST_CHECK(at_cap.size() == 2048 &&
                   emebalachat::account::AccountManager::PortalUrlAllowed(at_cap),
               "270101 W1R-SEC-11: a 2048-byte portal URL passes");
    std::string over_cap = at_cap;
    over_cap += 'a';
    TEST_CHECK(!emebalachat::account::AccountManager::PortalUrlAllowed(over_cap),
               "270101 W1R-SEC-11: a 2049-byte portal URL is rejected");
    TEST_CHECK(!emebalachat::account::AccountManager::PortalUrlAllowed(prefix),
               "270101 W1R-SEC-11: the prefix alone remains rejected");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 270101 account telemetry portal URL rules completed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] 270101 account telemetry portal URL rules: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

void TestAccountTelemetryTransportPins() {
    std::cout << "[RUN] Testing 270101 telemetry WinHTTP option pins..."
              << std::endl;
    const int failures_before = g_failed_count;
    const std::string client = LoadAccountTelemetrySource(
        L"src\\telemetry_client.cpp");
    const std::size_t post = client.find(
        "TelemetryTransportResponse WinHttpTelemetryTransport::PostPing(");
    const std::size_t end = client.find("// ---- pure attempt orchestration", post);
    TEST_CHECK(post != std::string::npos && end != std::string::npos && end > post,
               "270101 W1R-F-03: PostPing source region resolves");
    const std::string region = (post != std::string::npos && end > post)
                                   ? client.substr(post, end - post)
                                   : std::string{};

    const std::size_t open = region.find("::WinHttpOpen(");
    const std::size_t request = region.find("::WinHttpOpenRequest(");
    const std::size_t disable = region.find(
        "request.get(), WINHTTP_OPTION_DISABLE_FEATURE");
    TEST_CHECK(open != std::string::npos &&
                   region.find("WINHTTP_NO_PROXY_BYPASS, 0);", open) !=
                       std::string::npos &&
                   region.find("open_flags") == std::string::npos,
               "270101 W1R-F-03: WinHttpOpen receives flags 0");
    TEST_CHECK(request != std::string::npos && disable != std::string::npos &&
                   request < disable &&
                   region.find("WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_REDIRECTS |",
                               request) != std::string::npos &&
                   region.find("WINHTTP_DISABLE_AUTHENTICATION", request) !=
                       std::string::npos,
               "270101 W1R-F-03: request disables cookies, redirects and authentication");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 270101 telemetry WinHTTP option pins completed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] 270101 telemetry WinHTTP option pins: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

void TestAccountTelemetryShutdownPins() {
    std::cout << "[RUN] Testing 270101 AccountManager shutdown pins..."
              << std::endl;
    const int failures_before = g_failed_count;
    const std::string manager =
        LoadAccountTelemetrySource(L"src\\account_manager.cpp");
    const std::string header =
        LoadAccountTelemetrySource(L"src\\account_manager.hpp");

    const std::size_t worker = manager.find("void AccountManager::WorkerLoop() {");
    const std::size_t worker_end = manager.find("// ---- lifecycle", worker);
    TEST_CHECK(worker != std::string::npos && worker_end != std::string::npos &&
                   worker_end > worker,
               "270101 W1R-F-05: WorkerLoop source region resolves");
    const std::string worker_region =
        (worker != std::string::npos && worker_end > worker)
            ? manager.substr(worker, worker_end - worker)
            : std::string{};
    const std::size_t first_stop = worker_region.find(
        "if (stopping_.load(std::memory_order_acquire)) return;");
    const std::size_t wait = worker_region.find("queue_cv_.wait(");
    const std::size_t empty = worker_region.find("queue_.empty()");
    const std::size_t invoke = worker_region.find("task();");
    TEST_CHECK(first_stop != std::string::npos && first_stop < wait &&
                   first_stop < empty && first_stop < invoke,
               "270101 W1R-F-05: WorkerLoop checks stop before waiting or dequeuing");
    TEST_CHECK(worker_region.find("catch (const std::exception&)") !=
                   std::string::npos &&
                   worker_region.find("AUTH/Manager/002:") != std::string::npos,
               "270101 W1R-F-05: worker task exceptions are logged and contained");

    const std::size_t shutdown =
        manager.find("void AccountManager::Shutdown() {");
    const std::size_t shutdown_end = manager.find("// ---- requests", shutdown);
    TEST_CHECK(shutdown != std::string::npos &&
                   shutdown_end != std::string::npos && shutdown_end > shutdown,
               "270101 W1R-F-05: Shutdown source region resolves");
    const std::string shutdown_region =
        (shutdown != std::string::npos && shutdown_end > shutdown)
            ? manager.substr(shutdown, shutdown_end - shutdown)
            : std::string{};
    const std::size_t queue_lock =
        shutdown_region.find("std::lock_guard<std::mutex> lock(queue_mu_);");
    const std::size_t stop = shutdown_region.find("stopping_.store(");
    const std::size_t clear = shutdown_region.find("queue_.clear();");
    const std::size_t abort = shutdown_region.find(
        "WinHttpAuthTransport::AbortCurrent();");
    const std::size_t join = shutdown_region.find("worker_.join()");
    TEST_CHECK(queue_lock != std::string::npos && stop != std::string::npos &&
                   clear != std::string::npos && abort != std::string::npos &&
                   join != std::string::npos && queue_lock < stop && stop < clear &&
                   clear < join && abort < join,
               "270101 W1R-F-05: Shutdown drops queued tasks and aborts before join");
    TEST_CHECK(header.find("std::atomic<bool> enabled_") != std::string::npos,
               "270101 W1R-F-05: enabled_ is atomic");

    if (g_failed_count == failures_before) {
        std::cout << "[PASS] 270101 AccountManager shutdown pins completed."
                  << std::endl;
    } else {
        std::cout << "[FAIL] 270101 AccountManager shutdown pins: "
                  << (g_failed_count - failures_before) << " check(s) failed."
                  << std::endl;
    }
}

void RunAccountTelemetrySuite() {
    TestAccountTelemetryPortalUrlAllowed();
    TestAccountTelemetryTransportPins();
    TestAccountTelemetryShutdownPins();
}

} // namespace account_telemetry_tests
