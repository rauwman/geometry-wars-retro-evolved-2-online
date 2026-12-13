// Tests of the friends leaderboard client: the name rules, the server address, the small JSON reader, the calls and
// the background upload, over a fake transport. Needs no game files, no network and no ReXGlue.
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "online_client.h"

using namespace gw2::online;
using namespace std::chrono_literals;

static int g_failures = 0;
static void Check(bool ok, const std::string& what) {
  std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what.c_str());
  if (!ok) ++g_failures;
}
static void Section(const char* name) { std::printf("\n== %s\n", name); }

// Answers requests from a script and remembers them.
class FakeTransport final : public HttpTransport {
 public:
  using Handler = std::function<HttpResponse(const HttpRequest&, int call)>;
  explicit FakeTransport(Handler handler, std::shared_ptr<std::vector<HttpRequest>> log = nullptr,
                         std::shared_ptr<std::mutex> mutex = nullptr)
      : handler_(std::move(handler)),
        log_(log ? log : std::make_shared<std::vector<HttpRequest>>()),
        mutex_(mutex ? mutex : std::make_shared<std::mutex>()) {}

  HttpResponse Send(const HttpRequest& request) override {
    int call;
    {
      std::lock_guard lock(*mutex_);
      log_->push_back(request);
      call = static_cast<int>(log_->size());
    }
    return handler_(request, call);
  }

  std::vector<HttpRequest> Requests() const {
    std::lock_guard lock(*mutex_);
    return *log_;
  }

 private:
  Handler handler_;
  std::shared_ptr<std::vector<HttpRequest>> log_;
  std::shared_ptr<std::mutex> mutex_;
};

static HttpResponse Answer(int status, std::string body = {}) {
  HttpResponse r;
  r.status = status;
  r.body = std::move(body);
  return r;
}

static bool WaitFor(const std::function<bool()>& condition, std::chrono::milliseconds limit = 3000ms) {
  const auto end = std::chrono::steady_clock::now() + limit;
  while (std::chrono::steady_clock::now() < end) {
    if (condition()) return true;
    std::this_thread::sleep_for(5ms);
  }
  return condition();
}

static void TestNames() {
  Section("name rules");
  for (const char* ok : {"Zed", "Zed_R", "Zed R", "a", "7up", "Max.Muster-1", "123456789012345"}) {
    Check(NameProblem(ok).empty(), std::string("accepted: ") + ok);
  }
  // The same cases the server's tests reject.
  for (const std::string& bad : {std::string(), std::string(" Zed"), std::string("Zed "), std::string(16, 'x'),
                                std::string("\xC3\x9C" "nal"), std::string("a/b"), std::string("ab\n"),
                                std::string(".x"), std::string("-x"), std::string("_x")}) {
    Check(!NameProblem(bad).empty(), "rejected: \"" + bad + "\"");
  }
  Check(NameProblem("").find("Enter") != std::string::npos, "an empty name asks for one");
  Check(NameProblem("Zed ").find("end") != std::string::npos, "a trailing space is explained");
}

static void TestBaseUrl() {
  Section("server address");
  Check(NormalizeBaseUrl("https://leaderboard.example.org") == "https://leaderboard.example.org", "plain https address");
  Check(NormalizeBaseUrl("  https://leaderboard.example.org/  ") == "https://leaderboard.example.org", "trimmed, no trailing slash");
  Check(NormalizeBaseUrl("HTTPS://Host.Example/api//") == "https://Host.Example/api", "scheme lowered, prefix kept");
  Check(NormalizeBaseUrl("https://host:8443") == "https://host:8443", "port kept");
  Check(NormalizeBaseUrl("http://example.com").empty(), "plain http to the internet is refused");
  Check(NormalizeBaseUrl("http://localhost:8080") == "http://localhost:8080", "http to localhost");
  Check(NormalizeBaseUrl("http://192.168.20.254:8087") == "http://192.168.20.254:8087", "http to a LAN address");
  Check(NormalizeBaseUrl("http://10.1.2.3") == "http://10.1.2.3", "http to 10.x");
  Check(NormalizeBaseUrl("http://172.16.0.1") == "http://172.16.0.1", "http to 172.16");
  Check(NormalizeBaseUrl("http://172.31.255.1") == "http://172.31.255.1", "http to 172.31");
  Check(NormalizeBaseUrl("http://172.32.0.1").empty(), "172.32 is not private");
  Check(NormalizeBaseUrl("http://172.15.0.1").empty(), "172.15 is not private");
  Check(NormalizeBaseUrl("http://192.169.0.1").empty(), "192.169 is not private");
  Check(NormalizeBaseUrl("ftp://host").empty(), "other schemes are refused");
  Check(NormalizeBaseUrl("leaderboard.example.org").empty(), "a scheme is required");
  Check(NormalizeBaseUrl("https://").empty(), "a host is required");
  Check(NormalizeBaseUrl("").empty() && NormalizeBaseUrl("   ").empty(), "empty is unusable");
  Check(NormalizeBaseUrl("https://host/a b").empty(), "spaces inside are refused");
  Check(NormalizeBaseUrl("https://host/?x=1").empty(), "a query is refused");
}

static void TestJson() {
  Section("json");
  Check(JsonEscape("a\"b\\c\n\t") == "a\\\"b\\\\c\\n\\t", "escapes quote, backslash and control characters");
  Check(JsonEscape(std::string("\x01")) == "\\u0001", "low control characters become \\u escapes");
  Check(UrlEncode("Zed R") == "Zed%20R", "space is encoded");
  Check(UrlEncode("a-b_c.d~e") == "a-b_c.d~e", "unreserved characters stay");

  auto j = ParseFlatJson(R"({"xuid":"E00014A12C71D845","name":"Zed R","token":"abc-_","ok":true,"n":42,"x":null})");
  Check(j["xuid"] == "E00014A12C71D845" && j["name"] == "Zed R" && j["token"] == "abc-_", "strings");
  Check(j["ok"] == "true" && j["n"] == "42", "booleans and numbers come as text");
  Check(j.count("x") == 0, "null is skipped");

  j = ParseFlatJson(R"({"detail":[{"loc":["body","name"],"msg":"too long"}],"after":"yes"})");
  Check(j.count("detail") == 0 && j["after"] == "yes", "an array value is skipped and parsing goes on");
  j = ParseFlatJson(R"({"a":{"b":"}","c":[1,2,"]"]},"z":"1"})");
  Check(j.count("a") == 0 && j["z"] == "1", "nested braces inside strings do not confuse the skip");
  j = ParseFlatJson(R"({"s":"q\"uote\\ ä\n"})");
  Check(j["s"] == "q\"uote\\ \xC3\xA4\n", "escapes and \\u in strings");
  Check(ParseFlatJson("").empty() && ParseFlatJson("not json").empty() && ParseFlatJson("[1]").empty(),
        "no object, no members");
  Check(ParseFlatJson("{\"a\":\"unterminated").count("a") == 0, "a cut-off string is dropped");
  Check(ParseFlatJson("{\"a\":").empty(), "a missing value ends parsing");
}

static void TestCheckName() {
  Section("name check");
  int calls = 0;
  FakeTransport free_name([&](const HttpRequest&, int) {
    ++calls;
    return Answer(200, R"({"available":true,"reason":null})");
  });
  NameCheck r = CheckName(free_name, "https://s", "Zed R");
  Check(r.state == NameState::kAvailable, "a free name");
  const auto sent = free_name.Requests();
  Check(sent.size() == 1 && sent[0].method == "GET" && sent[0].url == "https://s/v1/name-available?name=Zed%20R" &&
            sent[0].bearer.empty(),
        "GET with the encoded name and no token");

  r = CheckName(free_name, "https://s", "Ünal");
  Check(r.state == NameState::kInvalid && !r.message.empty() && calls == 1, "a bad name is rejected without a request");
  r = CheckName(free_name, "", "Zed");
  Check(r.state == NameState::kUnreachable && calls == 1, "no server address, no request");

  FakeTransport taken([](const HttpRequest&, int) { return Answer(200, R"({"available":false,"reason":"taken"})"); });
  Check(CheckName(taken, "https://s", "Zed").state == NameState::kTaken, "a taken name");
  FakeTransport invalid([](const HttpRequest&, int) {
    return Answer(200, R"({"available":false,"reason":"invalid","message":"Server says no"})");
  });
  r = CheckName(invalid, "https://s", "Zed");
  Check(r.state == NameState::kInvalid && r.message == "Server says no", "the server's reason is passed on");
  FakeTransport limited([](const HttpRequest&, int) { return Answer(429); });
  Check(CheckName(limited, "https://s", "Zed").state == NameState::kUnreachable, "rate limited");
  FakeTransport down([](const HttpRequest&, int) { return Answer(0); });
  Check(CheckName(down, "https://s", "Zed").state == NameState::kUnreachable, "no connection");
  FakeTransport odd([](const HttpRequest&, int) { return Answer(200, "<html>proxy page</html>"); });
  Check(CheckName(odd, "https://s", "Zed").state == NameState::kUnreachable, "an answer that is not the API");
}

static void TestRegister() {
  Section("register");
  FakeTransport ok([](const HttpRequest&, int) {
    return Answer(201, R"({"xuid":"E00014A12C71D845","name":"Zed R","token":"tok-123"})");
  });
  RegisterResult r = Register(ok, "https://s", "Zed R");
  Check(r.ok() && r.account.token == "tok-123" && r.account.name == "Zed R" && r.account.xuid == "E00014A12C71D845",
        "success returns the account");
  const auto sent = ok.Requests();
  Check(sent.size() == 1 && sent[0].method == "POST" && sent[0].url == "https://s/v1/register" &&
            sent[0].body == R"({"name":"Zed R"})" && sent[0].bearer.empty(),
        "POST with the name only: no invite code, no token");

  const auto fails = [](int status, std::string body = {}) {
    FakeTransport t([=](const HttpRequest&, int) { return Answer(status, body); });
    return Register(t, "https://s", "Zed");
  };
  Check(fails(403, R"({"detail":"Registration is closed"})").error == AccountError::kClosed, "registration closed");
  Check(fails(409).error == AccountError::kNameTaken, "name taken");
  r = fails(422, R"({"detail":"Start with a letter or a digit."})");
  Check(r.error == AccountError::kInvalidName && r.message == "Start with a letter or a digit.",
        "the server's name rule is shown");
  r = fails(422, R"({"detail":[{"msg":"too long"}]})");
  Check(r.error == AccountError::kInvalidName && !r.message.empty(), "a validation list falls back to a plain sentence");
  Check(fails(429).error == AccountError::kRateLimited, "rate limited");
  Check(fails(0).error == AccountError::kUnreachable, "no connection");
  Check(fails(500).error == AccountError::kServer, "server error");
  Check(fails(201, "{}").error == AccountError::kServer, "success without a token is not trusted");
  Check(!fails(409).message.empty(), "every failure has a message");

  int calls = 0;
  FakeTransport none([&](const HttpRequest&, int) {
    ++calls;
    return Answer(201);
  });
  r = Register(none, "https://s", "Bad/Name");
  Check(r.error == AccountError::kInvalidName && calls == 0, "a bad name never reaches the server");
}

static void TestFriends() {
  Section("friend requests");
  FakeTransport sent_ok([](const HttpRequest&, int) {
    return Answer(201, R"({"status":"sent","xuid":"E000000000000003","name":"Ben"})");
  });
  FriendRequestResult r = SendFriendRequest(sent_ok, "https://s", "tok", "Ben");
  auto sent = sent_ok.Requests();
  Check(r.ok() && !r.friends && r.person.name == "Ben" && r.person.xuid == "E000000000000003" && sent.size() == 1 &&
            sent[0].method == "POST" && sent[0].url == "https://s/v1/friends/request" && sent[0].bearer == "tok" &&
            sent[0].body == R"({"to":"Ben"})",
        "a request sends the name and names the player");
  FakeTransport by_name([](const HttpRequest&, int) {
    return Answer(201, R"({"status":"sent","xuid":"E000000000000003","name":"Ben \"B\""})");
  });
  r = SendFriendRequest(by_name, "https://s", "tok", "  Ben \"B\"  ");
  Check(r.ok() && r.person.name == "Ben \"B\"" && by_name.Requests()[0].body == R"({"to":"Ben \"B\""})",
        "a name is trimmed and escaped");
  Check(FriendTarget("  Zed R ") == "Zed R" && FriendTarget("   ").empty() && FriendTarget("").empty() &&
            FriendTarget(std::string(41, 'a')).empty() && !FriendTarget(std::string(40, 'a')).empty(),
        "what the player typed: trimmed, not empty, not absurdly long");
  FakeTransport mutual([](const HttpRequest&, int) {
    return Answer(200, R"({"status":"friends","xuid":"E000000000000003","name":"Ben"})");
  });
  r = SendFriendRequest(mutual, "https://s", "tok", "Ben");
  Check(r.ok() && r.friends, "a request to someone who asked first makes friends at once");

  int calls = 0;
  FakeTransport none([&](const HttpRequest&, int) {
    ++calls;
    return Answer(200);
  });
  r = SendFriendRequest(none, "https://s", "tok", "   ");
  Check(!r.ok() && r.error == AccountError::kRefused && !r.message.empty() && calls == 0,
        "nothing typed never costs a request");

  const auto request_fails = [](int status, std::string body = {}) {
    FakeTransport t([=](const HttpRequest&, int) { return Answer(status, body); });
    return SendFriendRequest(t, "https://s", "tok", "Ben");
  };
  r = request_fails(404, R"({"detail":"No player has that name"})");
  Check(r.error == AccountError::kRefused && r.message == "No player has that name",
        "the server's sentence is shown for an unknown name");
  r = request_fails(409, R"({"detail":"Your friend list is full"})");
  Check(r.error == AccountError::kRefused && r.message == "Your friend list is full", "a full list");
  r = request_fails(422, R"({"detail":"That is you"})");
  Check(r.error == AccountError::kRefused && r.message == "That is you", "one's own name");
  Check(request_fails(429).error == AccountError::kRateLimited, "too many requests");
  Check(request_fails(401).error == AccountError::kBadToken, "an unknown account");
  Check(request_fails(0).error == AccountError::kUnreachable, "no connection");
  Check(request_fails(500).error == AccountError::kServer, "server error");
  Check(request_fails(201, "{}").error == AccountError::kServer, "an answer without a status is not trusted");
  Check(!request_fails(404).message.empty(), "every failure has a message");

  const auto answer = [](FriendAction action, int status = 200) {
    FakeTransport t([=](const HttpRequest&, int) { return Answer(status, R"({"status":"ok"})"); });
    const ActionResult result = AnswerFriend(t, "https://s", "tok", action, "E000000000000003");
    return std::make_pair(result, t.Requests());
  };
  const auto [accepted, accept_sent] = answer(FriendAction::kAccept);
  Check(accepted.ok() && accept_sent.size() == 1 && accept_sent[0].url == "https://s/v1/friends/accept" &&
            accept_sent[0].method == "POST" && accept_sent[0].bearer == "tok" &&
            accept_sent[0].body == R"({"xuid":"E000000000000003"})",
        "accept");
  Check(answer(FriendAction::kDecline).second[0].url == "https://s/v1/friends/decline", "decline");
  Check(answer(FriendAction::kCancel).second[0].url == "https://s/v1/friends/cancel", "cancel");
  Check(answer(FriendAction::kRemove).second[0].url == "https://s/v1/friends/remove", "remove");
  Check(answer(FriendAction::kAccept, 404).first.error == AccountError::kRefused, "no such request");
  Check(answer(FriendAction::kAccept, 0).first.error == AccountError::kUnreachable, "no connection");
}

static void TestDeleteAccount() {
  Section("delete account");
  FakeTransport ok([](const HttpRequest&, int) { return Answer(200, R"({"deleted":"E000000000000003"})"); });
  const ActionResult r = DeleteAccount(ok, "https://s", "tok");
  const auto sent = ok.Requests();
  Check(r.ok() && sent.size() == 1 && sent[0].method == "POST" && sent[0].url == "https://s/v1/me/delete" &&
            sent[0].bearer == "tok" && sent[0].body == R"({"confirm":"DELETE"})",
        "POST with the confirmation and the account key");
  FakeTransport gone([](const HttpRequest&, int) { return Answer(401); });
  Check(DeleteAccount(gone, "https://s", "tok").error == AccountError::kBadToken, "an account the server no longer knows");
  FakeTransport down([](const HttpRequest&, int) { return Answer(0); });
  const ActionResult d = DeleteAccount(down, "https://s", "tok");
  Check(d.error == AccountError::kUnreachable && !d.message.empty(), "no connection: nothing is deleted, the player is told");
}

static void TestEmailSignIn() {
  Section("e-mail sign-in");
  for (const char* good : {"a@b.cd", "first.last+tag@mail.example.org"}) Check(EmailProblem(good).empty(), good);
  for (const char* bad : {"", "a", "@b.cd", "a@b", "a@b.", "a b@c.de", "a@b@c.de", "<a@b.cd>", "a@.d"}) {
    Check(!EmailProblem(bad).empty(), std::string("not an address: ") + bad);
  }
  Check(!PasswordProblem("123456789").empty() && PasswordProblem("1234567890").empty(), "ten characters are enough");
  Check(!PasswordProblem("\xC3\xA4\xC3\xA4\xC3\xA4\xC3\xA4\xC3\xA4").empty(), "characters are counted, not bytes");

  FakeTransport info([](const HttpRequest&, int) {
    return Answer(200, R"({"available":true,"email":"a***@b.cd","password":true,"pending":false})");
  });
  const LoginInfo login = FetchLogin(info, "https://s", "tok");
  Check(login.ok() && login.available && login.email == "a***@b.cd" && login.has_password && !login.pending, "the account's sign-in is read");
  Check(info.Requests()[0].method == "GET" && info.Requests()[0].url == "https://s/v1/login" && info.Requests()[0].bearer == "tok", "GET /v1/login");
  FakeTransport old([](const HttpRequest&, int) { return Answer(404, R"({"detail":"Not found"})"); });
  Check(!FetchLogin(old, "https://s", "").available, "an older server does not offer it");

  FakeTransport done([](const HttpRequest&, int) { return Answer(200, R"({"sent":true})"); });
  Check(SetEmail(done, "https://s", "tok", " a@b.cd ", "pass\"word\\1").ok(), "an address is sent");
  Check(done.Requests()[0].method == "PUT" && done.Requests()[0].bearer == "tok" &&
            done.Requests()[0].body == R"({"email":"a@b.cd","password":"pass\"word\\1"})", "trimmed and escaped");
  Check(!SetEmail(done, "https://s", "tok", "nope", "1234567890").ok() && !SetEmail(done, "https://s", "tok", "a@b.cd", "short").ok() &&
            !SetPassword(done, "https://s", "tok", "short").ok() && !RequestPasswordReset(done, "https://s", "x").ok() &&
            done.Requests().size() == 1, "bad input never costs a request");
  Check(RequestPasswordReset(done, "https://s", "a@b.cd").ok() && done.Requests()[1].bearer.empty() &&
            done.Requests()[1].url == "https://s/v1/login/reset", "a reset needs no key");
  Check(RemoveEmail(done, "https://s", "tok").ok() && done.Requests()[2].url == "https://s/v1/login/remove", "removal");

  FakeTransport in([](const HttpRequest&, int) { return Answer(200, R"({"xuid":"E000","name":"Zed","token":"new-key"})"); });
  const RegisterResult r = SignIn(in, "https://s", "a@b.cd", "1234567890");
  Check(r.ok() && r.account.name == "Zed" && r.account.token == "new-key", "signing in gives this device a key");
  const auto failure = [](int status, const char* body) {
    FakeTransport t([=](const HttpRequest&, int) { return Answer(status, body); });
    return SignIn(t, "https://s", "a@b.cd", "1234567890");
  };
  Check(failure(401, R"({"detail":"x"})").message == "Wrong e-mail address or password.", "wrong password");
  Check(failure(403, R"({"detail":"This account has been suspended"})").message.find("suspended") != std::string::npos, "the server's reason is shown");
  Check(failure(429, "").error == AccountError::kRateLimited && failure(0, "").error == AccountError::kUnreachable &&
            failure(200, "{}").error == AccountError::kServer && failure(200, R"({"name":"Zed"})").error == AccountError::kServer, "other failures");
}

static void TestRestore() {
  Section("restore");
  FakeTransport ok([](const HttpRequest&, int) { return Answer(200, R"({"xuid":"E00000000000002A","name":"Zed R"})"); });
  const RegisterResult r = Restore(ok, "https://s", "secret-token");
  Check(r.ok() && r.account.name == "Zed R" && r.account.token == "secret-token" && r.account.xuid == "E00000000000002A",
        "the server's name and id, the same key");
  const auto sent = ok.Requests();
  Check(sent.size() == 1 && sent[0].method == "GET" && sent[0].url == "https://s/v1/me" && sent[0].bearer == "secret-token",
        "GET /v1/me with the key");
  const auto code = [](int status) {
    FakeTransport t([=](const HttpRequest&, int) { return Answer(status); });
    return Restore(t, "https://s", "tok").error;
  };
  Check(code(401) == AccountError::kBadToken, "unknown key");
  Check(code(0) == AccountError::kUnreachable, "no connection");
  Check(code(429) == AccountError::kRateLimited, "rate limited");
  Check(code(500) == AccountError::kServer, "server error");
  FakeTransport odd([](const HttpRequest&, int) { return Answer(200, "<html>proxy</html>"); });
  Check(Restore(odd, "https://s", "tok").error == AccountError::kServer, "a reply without a name is an error");
  int calls = 0;
  FakeTransport counting([&](const HttpRequest&, int) { ++calls; return Answer(200); });
  Check(Restore(counting, "https://s", "").error == AccountError::kBadToken &&
            Restore(counting, "https://s", "two words").error == AccountError::kBadToken &&
            Restore(counting, "https://s", std::string(300, 'a')).error == AccountError::kBadToken && calls == 0,
        "a malformed key never reaches the server");
}

static void TestPostScores() {
  Section("score upload");
  FakeTransport ok([](const HttpRequest&, int) { return Answer(200, R"({"revision":3,"results":[]})"); });
  std::string message;
  Check(PostScores(ok, "https://s", "tok", {{1, 123456}, {4, 9}}, &message) == UploadResult::kOk, "success");
  const auto sent = ok.Requests();
  Check(sent.size() == 1 && sent[0].method == "POST" && sent[0].url == "https://s/v1/scores" && sent[0].bearer == "tok" &&
            sent[0].body == R"({"scores":[{"view":1,"score":123456},{"view":4,"score":9}]})",
        "POST /v1/scores with every view");
  const auto result = [](int status) {
    FakeTransport t([=](const HttpRequest&, int) { return Answer(status); });
    return PostScores(t, "https://s", "tok", {{0, 1}});
  };
  Check(result(401) == UploadResult::kRejected, "an unknown token is final");
  Check(result(422) == UploadResult::kRejected, "a refused request is final");
  Check(result(404) == UploadResult::kRejected, "a wrong address is final");
  Check(result(0) == UploadResult::kRetry, "no connection is retried");
  Check(result(429) == UploadResult::kRetry, "rate limiting is retried");
  Check(result(503) == UploadResult::kRetry, "a failing server is retried");
  FakeTransport down([](const HttpRequest&, int) {
    HttpResponse r;
    r.error = "could not connect to the server";
    return r;
  });
  PostScores(down, "https://s", "tok", {{0, 1}}, &message);
  Check(message == "could not connect to the server", "the transport's reason is kept for the log");
}

static void TestRetryDelay() {
  Section("retry delay");
  Check(RetryDelayMs(0, 15000, 900000) == 15000, "first retry");
  Check(RetryDelayMs(1, 15000, 900000) == 30000 && RetryDelayMs(2, 15000, 900000) == 60000, "doubles");
  Check(RetryDelayMs(10, 15000, 900000) == 900000, "capped");
  Check(RetryDelayMs(1000000, 15000, 900000) == 900000, "no overflow for a huge attempt count");
}

static void TestClient() {
  Section("background upload");
  const ClientConfig config{"https://s", "tok"};
  std::mutex score_mutex;
  std::map<uint32_t, int64_t> scores{{1, 100}};
  const OnlineClient::Snapshot snapshot = [&] {
    std::lock_guard lock(score_mutex);
    return scores;
  };
  std::vector<std::string> logs;
  std::mutex log_mutex;
  const OnlineClient::Log log = [&](const std::string& line) {
    std::lock_guard lock(log_mutex);
    logs.push_back(line);
  };

  {
    auto transport = std::make_unique<FakeTransport>([](const HttpRequest&, int) { return Answer(200); });
    FakeTransport* seen = transport.get();
    OnlineClient client(config, std::move(transport), snapshot, log);
    Check(WaitFor([&] { return client.Uploads() == 1; }), "the first upload happens by itself at start");
    {
      std::lock_guard lock(score_mutex);
      scores[1] = 250;
      scores[3] = 7;
    }
    client.ScoresChanged();
    Check(WaitFor([&] { return client.Uploads() == 2; }), "a changed score is uploaded");
    const auto sent = seen->Requests();
    Check(sent.size() == 2 && sent[0].body == R"({"scores":[{"view":1,"score":100}]})" &&
              sent[1].body == R"({"scores":[{"view":1,"score":250},{"view":3,"score":7}]})",
          "each upload carries the whole current snapshot");
    Check(!client.Rejected(), "not rejected");
  }

  {
    scores = {};
    auto transport = std::make_unique<FakeTransport>([](const HttpRequest&, int) { return Answer(200); });
    FakeTransport* seen = transport.get();
    OnlineClient client(config, std::move(transport), snapshot, log);
    client.ScoresChanged();
    std::this_thread::sleep_for(100ms);
    Check(seen->Requests().empty() && client.Uploads() == 0, "nothing to upload, no request");
    scores = {{1, 100}};
  }

  {
    auto transport = std::make_unique<FakeTransport>(
        [](const HttpRequest&, int call) { return call <= 2 ? Answer(503) : Answer(200); });
    FakeTransport* seen = transport.get();
    OnlineClient client(config, std::move(transport), snapshot, log, {10, 40});
    Check(WaitFor([&] { return client.Uploads() == 1; }), "a failing server is retried until it works");
    Check(seen->Requests().size() == 3, "two failures then a success: three requests");
    std::lock_guard lock(log_mutex);
    Check(!logs.empty() && logs.back().find("retry") != std::string::npos, "the first failure is logged once");
  }

  {
    auto transport = std::make_unique<FakeTransport>([](const HttpRequest&, int) { return Answer(401); });
    FakeTransport* seen = transport.get();
    OnlineClient client(config, std::move(transport), snapshot, log);
    Check(WaitFor([&] { return client.Rejected(); }), "a rejected token switches uploads off");
    client.ScoresChanged();
    std::this_thread::sleep_for(100ms);
    Check(seen->Requests().size() == 1, "and nothing more is sent");
  }

  {
    // A long pause after a failure must not hold back a new score.
    auto transport = std::make_unique<FakeTransport>(
        [](const HttpRequest&, int call) { return call == 1 ? Answer(0) : Answer(200); });
    FakeTransport* seen = transport.get();
    OnlineClient client(config, std::move(transport), snapshot, log, {60000, 60000});
    Check(WaitFor([&] { return seen->Requests().size() == 1; }), "first request fails");
    std::this_thread::sleep_for(50ms);
    client.ScoresChanged();
    Check(WaitFor([&] { return client.Uploads() == 1; }), "a new score ends the pause early");
  }

  {
    // Shutting down during a long pause is quick.
    auto transport = std::make_unique<FakeTransport>([](const HttpRequest&, int) { return Answer(0); });
    FakeTransport* seen = transport.get();
    const auto start = std::chrono::steady_clock::now();
    {
      OnlineClient client(config, std::move(transport), snapshot, log, {60000, 60000});
      WaitFor([&] { return seen->Requests().size() == 1; });
    }
    Check(std::chrono::steady_clock::now() - start < 2s, "the destructor does not wait out the pause");
  }
}

static void TestPutReplay() {
  Section("replay upload");
  const std::string file("GW2R\x01\x00\xFF payload", 14);
  {
    FakeTransport ok([](const HttpRequest&, int) { return Answer(200); });
    std::string why;
    Check(PutReplay(ok, "https://s", "tok", 2, 4711, file, &why) == ReplayUploadResult::kOk, "accepted");
    const auto sent = ok.Requests();
    Check(sent.size() == 1 && sent[0].method == "PUT" && sent[0].url == "https://s/v1/replay/2" &&
              sent[0].bearer == "tok" && sent[0].body == file && sent[0].content_type == "application/octet-stream",
          "PUT of the raw bytes to /v1/replay/<view> with the account key");
    bool has_score = false;
    for (const auto& [name, value] : sent[0].headers) has_score |= name == "X-Score" && value == "4711";
    Check(has_score, "the score travels in X-Score");
  }
  auto result = [&](int status) {
    FakeTransport t([status](const HttpRequest&, int) { return Answer(status); });
    return PutReplay(t, "https://s", "tok", 0, 1, "x");
  };
  Check(result(0) == ReplayUploadResult::kRetry, "no connection: retry");
  Check(result(429) == ReplayUploadResult::kRetry, "rate limited: retry");
  Check(result(500) == ReplayUploadResult::kRetry && result(503) == ReplayUploadResult::kRetry, "server trouble: retry");
  Check(result(401) == ReplayUploadResult::kRejected, "unknown key: rejected for good");
  Check(result(409) == ReplayUploadResult::kSkip, "the server holds another score: skip this file");
  Check(result(422) == ReplayUploadResult::kSkip, "not a usable replay: skip this file");
  Check(result(404) == ReplayUploadResult::kSkip, "anything else in 4xx: skip this file");
}

static void TestReplayDownloadAndReport() {
  Section("replay download and report");
  const std::string file("GW2R\x01\x00 bytes\xFF", 12);
  {
    FakeTransport ok([&](const HttpRequest&, int) { return Answer(200, file); });
    const FetchedReplay got = GetReplay(ok, "https://s", "tok", "E00031F987E6C6C6", 4);
    const auto sent = ok.Requests();
    Check(got.result == ReplayFetch::kOk && got.file == file, "the bytes come back untouched");
    Check(sent.size() == 1 && sent[0].method == "GET" && sent[0].url == "https://s/v1/replay/E00031F987E6C6C6/4" &&
              sent[0].bearer == "tok" && sent[0].accept == "*/*",
          "GET /v1/replay/<xuid>/<view> with the account key and any accept");
  }
  auto fetch = [&](int status) {
    FakeTransport t([status](const HttpRequest&, int) { return Answer(status); });
    return GetReplay(t, "https://s", "tok", "E00031F987E6C6C6", 1).result;
  };
  Check(fetch(404) == ReplayFetch::kMissing, "404: no such replay");
  Check(fetch(0) == ReplayFetch::kRetry && fetch(429) == ReplayFetch::kRetry && fetch(503) == ReplayFetch::kRetry,
        "no connection, rate limit and server trouble are retried");
  Check(fetch(401) == ReplayFetch::kRejected, "401: the key is refused");
  {
    // Anything that is not a player id never becomes a request.
    FakeTransport t([](const HttpRequest&, int) { return Answer(200, "x"); });
    const auto bad = GetReplay(t, "https://s", "tok", "../admin", 1);
    const auto shortId = GetReplay(t, "https://s", "tok", "E00031F987E6C6", 1);
    const auto report = ReportReplay(t, "https://s", "tok", "../admin", 1, 5);
    Check(bad.result == ReplayFetch::kMissing && shortId.result == ReplayFetch::kMissing && t.Requests().empty() &&
              report == ReportResult::kStale,
          "a malformed player id sends nothing");
  }

  {
    FakeTransport ok([](const HttpRequest&, int) { return Answer(200, "{\"reported\":true}"); });
    Check(ReportReplay(ok, "https://s", "tok", "E00031F987E6C6C6", 4, 1234567) == ReportResult::kOk, "reported");
    const auto sent = ok.Requests();
    Check(sent.size() == 1 && sent[0].method == "POST" && sent[0].url == "https://s/v1/replay/report" &&
              sent[0].bearer == "tok" &&
              sent[0].body == "{\"xuid\":\"E00031F987E6C6C6\",\"view\":4,\"score\":1234567}",
          "POST /v1/replay/report with xuid, view and the watched score");
  }
  auto report = [&](int status) {
    FakeTransport t([status](const HttpRequest&, int) { return Answer(status); });
    return ReportReplay(t, "https://s", "tok", "E00031F987E6C6C6", 1, 5);
  };
  Check(report(409) == ReportResult::kStale && report(404) == ReportResult::kStale && report(422) == ReportResult::kStale,
        "a replaced replay, a missing one or your own: nothing to report");
  Check(report(0) == ReportResult::kRetry && report(429) == ReportResult::kRetry && report(500) == ReportResult::kRetry,
        "network and server trouble are retried");
  Check(report(401) == ReportResult::kRejected, "401: the key is refused");
}

static void TestReplayClient() {
  Section("replays in the background upload");
  const ClientConfig config{"https://s", "tok"};
  const OnlineClient::Snapshot no_scores = [] { return std::map<uint32_t, int64_t>{}; };
  const OnlineClient::Log quiet = [](const std::string&) {};

  struct Shelf {
    std::mutex mutex;
    std::vector<PendingReplay> pending;
    std::vector<std::pair<uint32_t, int64_t>> sent;
  };

  auto hooks_for = [](Shelf& shelf) {
    ReplayHooks hooks;
    hooks.pending = [&shelf] {
      std::lock_guard lock(shelf.mutex);
      return shelf.pending;
    };
    hooks.sent = [&shelf](uint32_t view, int64_t score) {
      std::lock_guard lock(shelf.mutex);
      shelf.sent.emplace_back(view, score);
      std::erase_if(shelf.pending, [&](const PendingReplay& r) { return r.view == view && r.score == score; });
    };
    return hooks;
  };

  {
    // A replay saved earlier goes up at start, though no score changed in this run.
    Shelf shelf;
    shelf.pending = {{1, 900, "aaa"}, {4, 50, "bbb"}};
    auto transport = std::make_unique<FakeTransport>([](const HttpRequest&, int) { return Answer(200); });
    FakeTransport* seen = transport.get();
    OnlineClient client(config, std::move(transport), no_scores, quiet, {}, {}, hooks_for(shelf));
    Check(WaitFor([&] { return client.ReplayUploads() == 2; }), "both saved replays are uploaded at start");
    const auto sent = seen->Requests();
    Check(sent.size() == 2 && sent[0].url == "https://s/v1/replay/1" && sent[1].url == "https://s/v1/replay/4",
          "one PUT per replay, no score POST when there is no score");
    std::lock_guard lock(shelf.mutex);
    Check(shelf.sent.size() == 2 && shelf.sent[0] == std::make_pair(1u, int64_t(900)), "each upload is reported as sent");
  }

  {
    // The score goes first, then the replay of that score.
    Shelf shelf;
    shelf.pending = {{2, 77, "ccc"}};
    std::map<uint32_t, int64_t> scores{{2, 77}};
    auto transport = std::make_unique<FakeTransport>([](const HttpRequest&, int) { return Answer(200); });
    FakeTransport* seen = transport.get();
    OnlineClient client(config, std::move(transport), [&] { return scores; }, quiet, {}, {}, hooks_for(shelf));
    Check(WaitFor([&] { return client.ReplayUploads() == 1; }), "replay uploaded");
    const auto sent = seen->Requests();
    Check(sent.size() == 2 && sent[0].method == "POST" && sent[0].url == "https://s/v1/scores" && sent[1].method == "PUT",
          "the score is posted before its replay");
  }

  {
    // A failed score upload holds the replays back.
    Shelf shelf;
    shelf.pending = {{2, 77, "ccc"}};
    std::map<uint32_t, int64_t> scores{{2, 77}};
    auto transport = std::make_unique<FakeTransport>(
        [](const HttpRequest& r, int) { return r.method == "POST" ? Answer(0) : Answer(200); });
    FakeTransport* seen = transport.get();
    OnlineClient client(config, std::move(transport), [&] { return scores; }, quiet, {60000, 60000}, {}, hooks_for(shelf));
    Check(WaitFor([&] { return seen->Requests().size() == 1; }), "the score fails");
    std::this_thread::sleep_for(50ms);
    Check(seen->Requests().size() == 1 && client.ReplayUploads() == 0, "no replay is sent after a failed score upload");
  }

  {
    // 409 skips the file but the next one still goes, and the skipped one is not marked as sent.
    Shelf shelf;
    shelf.pending = {{0, 10, "x"}, {1, 20, "y"}};
    auto transport = std::make_unique<FakeTransport>(
        [](const HttpRequest& r, int) { return r.url.back() == '0' ? Answer(409) : Answer(200); });
    OnlineClient client(config, std::move(transport), no_scores, quiet, {}, {}, hooks_for(shelf));
    Check(WaitFor([&] { return client.ReplayUploads() == 1; }), "the second replay still goes up");
    std::lock_guard lock(shelf.mutex);
    Check(shelf.sent.size() == 1 && shelf.sent[0].first == 1 && shelf.pending.size() == 1 && shelf.pending[0].view == 0,
          "the skipped replay stays pending");
    Check(!client.Rejected(), "a skipped replay does not end the uploads");
  }

  {
    // A broken connection is retried with the usual pause.
    Shelf shelf;
    shelf.pending = {{3, 5, "z"}};
    auto transport = std::make_unique<FakeTransport>([](const HttpRequest&, int call) { return call == 1 ? Answer(0) : Answer(200); });
    OnlineClient client(config, std::move(transport), no_scores, quiet, {20, 20}, {}, hooks_for(shelf));
    Check(WaitFor([&] { return client.ReplayUploads() == 1; }), "a replay that failed on the network is retried");
  }

  {
    // A refused key ends the uploads for this run.
    Shelf shelf;
    shelf.pending = {{3, 5, "z"}};
    auto transport = std::make_unique<FakeTransport>([](const HttpRequest&, int) { return Answer(401); });
    OnlineClient client(config, std::move(transport), no_scores, quiet, {}, {}, hooks_for(shelf));
    Check(WaitFor([&] { return client.Rejected(); }), "401 on a replay stops the uploads");
  }

  {
    // A client without hooks behaves as before.
    auto transport = std::make_unique<FakeTransport>([](const HttpRequest&, int) { return Answer(200); });
    FakeTransport* seen = transport.get();
    OnlineClient client(config, std::move(transport), no_scores, quiet);
    std::this_thread::sleep_for(50ms);
    Check(seen->Requests().empty() && client.ReplayUploads() == 0, "no hooks, no replay traffic");
  }
}

int main() {
  TestNames();
  TestBaseUrl();
  TestJson();
  TestCheckName();
  TestRegister();
  TestFriends();
  TestDeleteAccount();
  TestRestore();
  TestEmailSignIn();
  TestPostScores();
  TestRetryDelay();
  TestClient();
  TestPutReplay();
  TestReplayClient();
  TestReplayDownloadAndReport();
  std::printf("\n%s: %d failure(s)\n", g_failures ? "ONLINE TESTS FAILED" : "ONLINE TESTS OK", g_failures);
  return g_failures ? 1 : 0;
}
