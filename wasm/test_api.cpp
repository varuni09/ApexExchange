// Native tests of the C interface (the same functions WebAssembly exports). Prints sample JSON for Node to validate.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
extern "C" {
void* apex_create(); void apex_destroy(void*);
const char* apex_reset(void*); const char* apex_submit(void*, int, int, double, double);
const char* apex_cancel(void*, double); const char* apex_snapshot(void*); const char* apex_trades(void*, double);
const char* apex_seed_market(void*, double, double); const char* apex_run_scenario(double, double); const char* apex_info();
}
static int g_fail = 0, g_checks = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
static bool has(const std::string& s, const char* t) { return s.find(t) != std::string::npos; }
static long long num(const std::string& s, const char* key) {
    const std::string k = std::string("\"") + key + "\":"; const auto p = s.find(k);
    return p == std::string::npos ? -1 : std::atoll(s.c_str() + p + k.size());
}
int main() {
    void* h = apex_create(); CHECK(h);
    std::string r;
    // FIFO at one price, execution at the resting price, partial fill.
    apex_submit(h, 0, 0, 1000000, 10);                       // #1 buy 10 @ 100.00
    apex_submit(h, 0, 0, 1000000, 10);                       // #2 buy 10 @ 100.00 (behind #1)
    r = apex_submit(h, 1, 0, 990000, 15);                    // #3 sell 15 @ 99.00 crosses
    CHECK(num(r, "filled") == 15 && num(r, "resting") == 0);
    CHECK(has(r, "\"buy\":1,\"sell\":3,\"price\":1000000,\"qty\":10"));   // #1 first, at the RESTING price
    CHECK(has(r, "\"buy\":2,\"sell\":3,\"price\":1000000,\"qty\":5"));    // then #2, partially
    r = apex_snapshot(h);
    CHECK(num(r, "order_count") == 1 && has(r, "\"invariants_ok\":true") && has(r, "{\"price\":1000000,\"qty\":5,\"orders\":1}"));
    // Sweep several levels; the market remainder is cancelled, not rested.
    apex_submit(h, 1, 0, 1010000, 20); apex_submit(h, 1, 0, 1020000, 20);
    r = apex_submit(h, 0, 1, 0, 100);                        // market buy 100 against 40 available
    CHECK(num(r, "filled") == 40 && num(r, "cancelled") == 60 && num(r, "resting") == 0);
    CHECK(has(r, "\"price\":1010000") && has(r, "\"price\":1020000"));
    // Conservation on a limit order that partly rests.
    apex_submit(h, 1, 0, 1030000, 30);
    r = apex_submit(h, 0, 0, 1030000, 50);
    CHECK(num(r, "filled") + num(r, "resting") + num(r, "cancelled") == 50 && num(r, "resting") == 20);
    // Cancel.
    long long rest_id = num(r, "id");
    r = apex_cancel(h, (double)rest_id); CHECK(has(r, "\"cancelled\":true"));
    r = apex_cancel(h, (double)rest_id); CHECK(has(r, "\"cancelled\":false"));
    r = apex_cancel(h, 987654); CHECK(has(r, "\"cancelled\":false"));
    // Trade history with sequence numbers.
    r = apex_trades(h, 0); CHECK(num(r, "last_seq") == 5);
    r = apex_trades(h, 3); CHECK(has(r, "\"seq\":4") && has(r, "\"seq\":5") && !has(r, "\"seq\":3,"));
    // Invalid input is refused with an error and leaves the book untouched.
    const long long before = num(apex_snapshot(h), "order_count");
    CHECK(has(apex_submit(h, 0, 0, 1000000, 0), "error"));
    CHECK(has(apex_submit(h, 0, 0, 1000000, 1000001), "error"));
    CHECK(has(apex_submit(h, 0, 0, 1000000, 1.5), "error"));
    CHECK(has(apex_submit(h, 0, 0, 1000000, -3), "error"));
    CHECK(has(apex_submit(h, 0, 0, 0, 10), "error"));
    CHECK(has(apex_submit(h, 0, 0, 1000000.5, 10), "error"));
    CHECK(has(apex_submit(h, 0, 0, 1e12, 10), "error"));
    CHECK(has(apex_submit(h, 0, 0, std::strtod("nan", nullptr), 10), "error"));
    CHECK(has(apex_submit(h, 0, 0, std::strtod("inf", nullptr), 10), "error"));
    CHECK(has(apex_submit(h, 2, 0, 1000000, 10), "error"));
    CHECK(has(apex_submit(h, 0, 5, 1000000, 10), "error"));
    CHECK(has(apex_cancel(h, 0), "error") && has(apex_cancel(h, 1.5), "error") && has(apex_cancel(h, 1e300), "error"));
    CHECK(has(apex_trades(h, -1), "error"));
    CHECK(has(apex_seed_market(h, 1, 0), "error") && has(apex_seed_market(h, 1, 5001), "error"));
    CHECK(has(apex_submit(nullptr, 0, 0, 1000000, 10), "error"));
    CHECK(num(apex_snapshot(h), "order_count") == before);
    // Resting-order cap: the 5001st limit order is refused, market orders still work.
    apex_reset(h);
    int accepted = 0;
    for (int i = 0; i < 5200; ++i) if (!has(apex_submit(h, 0, 0, 500000 + i, 1), "error")) ++accepted;
    CHECK(accepted == 5000);
    CHECK(!has(apex_submit(h, 1, 1, 0, 1), "error"));
    // Reset restores a clean session (ids restart at 1).
    apex_reset(h);
    r = apex_snapshot(h); CHECK(num(r, "order_count") == 0 && num(r, "trade_count") == 0 && has(r, "\"best_bid\":null"));
    CHECK(num(apex_submit(h, 0, 0, 1000000, 1), "id") == 1);
    // Synthetic market is deterministic and keeps the invariants.
    apex_reset(h); apex_seed_market(h, 7, 3000); std::string a = apex_snapshot(h);
    apex_reset(h); apex_seed_market(h, 7, 3000); std::string b = apex_snapshot(h);
    CHECK(a == b && has(a, "\"invariants_ok\":true"));
    // Scenario digests: stable, seed-dependent, invariants hold.
    const std::string s1 = apex_run_scenario(42, 50000), s2 = apex_run_scenario(42, 50000), s3 = apex_run_scenario(43, 50000);
    CHECK(s1 == s2 && s1 != s3 && has(s1, "\"invariants_ok\":true"));
    CHECK(has(apex_run_scenario(1, 0), "error") && has(apex_run_scenario(-1, 10), "error"));
    // Many sessions created and destroyed (checked for leaks under ASan).
    for (int i = 0; i < 300; ++i) { void* t = apex_create(); apex_seed_market(t, (double)i, 200); apex_destroy(t); }
    apex_destroy(nullptr);
    // Sample JSON for the Node validator.
    apex_reset(h); apex_seed_market(h, 5, 400);
    std::printf("JSON %s\n", apex_snapshot(h));   // one call at a time: each result is overwritten by the next call
    std::printf("JSON %s\n", apex_trades(h, 0));
    std::printf("JSON %s\n", apex_submit(h, 0, 0, 1000000, 5));
    std::printf("JSON %s\n", apex_info());
    std::printf("JSON %s\n", apex_submit(h, 9, 0, 1, 1));
    apex_destroy(h);
    std::printf("%d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
