#pragma once

#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

// The friends leaderboard: a small HTTPS API (see the server's README). Nothing here touches the runtime, so the
// whole file is testable with a fake transport.
namespace gw2::online {

constexpr size_t kMaxNameLength = 15;  // the game's gamertag buffer is 16 bytes including the terminator

// Why an online name is not acceptable, or an empty string when it is. The server applies the same rules.
std::string NameProblem(std::string_view name);

// "https://host[:port][/prefix]" without a trailing slash, or an empty string when the address is unusable. Plain
// http is accepted only for a server on this PC or in a private network, for testing.
std::string NormalizeBaseUrl(std::string_view url);

std::string JsonEscape(std::string_view text);
std::string UrlEncode(std::string_view text);

// The members of a flat JSON object that are strings, booleans or numbers (as text). Anything else is skipped.
// Enough for the server's small answers; not a general JSON parser.
std::map<std::string, std::string> ParseFlatJson(std::string_view json);

// The release signature key, "<id>:<64 hex digits>"; the program starts with the one built in (tests set their own).
void SetReleaseKey(std::string_view spec);

struct HttpRequest {
  std::string method;  // GET, POST, PUT
  std::string url;
  std::string body;  // JSON unless content_type says otherwise, empty for none
  std::string content_type = "application/json";  // of the body
  std::string accept = "application/json";
  std::vector<std::pair<std::string, std::string>> headers;  // further headers, e.g. {"X-Score", "123"}
  std::string bearer;
  int timeout_ms = 8000;
  std::string if_none_match;  // an ETag from an earlier answer, empty for none
  // Takes the body of a download piece by piece, so it may be large; false stops. Redirects are followed then, to HTTPS
  // only, and timeout_ms is for each step and not for all of it.
  std::function<bool(const char*, size_t)> receive;
};

struct HttpResponse {
  int status = 0;  // 0: no answer at all (see error)
  std::string body;
  std::string error;
  std::string etag;  // the answer's ETag header, when it has one
};

class HttpTransport {
 public:
  virtual ~HttpTransport() = default;
  virtual HttpResponse Send(const HttpRequest& request) = 0;
};

// WinHTTP on Windows. Other platforms get a transport that always fails with an explanation.
std::unique_ptr<HttpTransport> MakeSystemTransport();

// -- Calls. All of them block, so they belong on a worker thread.

enum class NameState { kAvailable, kTaken, kInvalid, kUnreachable };

struct NameCheck {
  NameState state = NameState::kUnreachable;
  std::string message;
};

// The rules are checked here first, so a bad name never costs a request.
NameCheck CheckName(HttpTransport& transport, const std::string& base_url, std::string_view name);

enum class AccountError {
  kNone,
  kInvalidName,
  kNameTaken,
  kClosed,
  kRefused,  // the server said no and explained why in `message` (unknown name, full friend list, ...)
  kRateLimited,
  kBadToken,
  kUnreachable,
  kServer,
};

struct Account {
  std::string name;
  std::string token;
  std::string xuid;
};

struct RegisterResult {
  AccountError error = AccountError::kServer;
  std::string message;
  Account account;
  bool ok() const { return error == AccountError::kNone; }
};

RegisterResult Register(HttpTransport& transport, const std::string& base_url, std::string_view name);

// Signs in with an account key (the private token of a name created earlier, e.g. before a reinstall): asks the
// server whose it is. The account carries the server's name and id and the same token.
RegisterResult Restore(HttpTransport& transport, const std::string& base_url, const std::string& token);

struct ActionResult {
  AccountError error = AccountError::kServer;
  std::string message;
  bool ok() const { return error == AccountError::kNone; }
};

// -- E-mail sign-in, optional: an address and a password that get the account back on another device.

struct LoginInfo : ActionResult {
  bool available = false;  // the server offers it
  std::string email;       // shortened by the server ("a***@example.org"), empty for none
  bool has_password = false;
  bool pending = false;  // a link was sent and not used yet
};
// Without a token only `available` is filled in.
LoginInfo FetchLogin(HttpTransport& transport, const std::string& base_url, const std::string& token);

// Why an address or a password cannot be used, or an empty string. The server checks them again.
std::string EmailProblem(std::string_view email);
std::string PasswordProblem(std::string_view password);

// Asks the server to send a link to the address. It belongs to the account once the link was opened.
ActionResult SetEmail(HttpTransport& transport, const std::string& base_url, const std::string& token,
                      std::string_view email, std::string_view password);
ActionResult SetPassword(HttpTransport& transport, const std::string& base_url, const std::string& token,
                         std::string_view password);
ActionResult RemoveEmail(HttpTransport& transport, const std::string& base_url, const std::string& token);

// The account carries a new key for this device; keys of other devices stay valid.
RegisterResult SignIn(HttpTransport& transport, const std::string& base_url, std::string_view email,
                      std::string_view password);
// Succeeds for an unknown address too: the server does not tell.
ActionResult RequestPasswordReset(HttpTransport& transport, const std::string& base_url, std::string_view email);

// -- Friends. A player asks another by name; the other one has to accept.

// Deletes the account on the server: the name, the scores, the friendships. The caller forgets the account key.
ActionResult DeleteAccount(HttpTransport& transport, const std::string& base_url, const std::string& token);

struct Person {
  std::string xuid;  // the server's id, 16 hex digits
  std::string name;
};

struct FriendRequestResult : ActionResult {
  bool friends = false;  // true: the two of you are friends now (the other one had asked you first)
  Person person;         // the player who was asked
};
// What the player typed to find a friend: a player name, trimmed. Empty when there is nothing usable.
std::string FriendTarget(std::string_view text);

// Asks the player with that name to be friends. The request counts once they accept it.
FriendRequestResult SendFriendRequest(HttpTransport& transport, const std::string& base_url, const std::string& token,
                                      std::string_view name);

enum class FriendAction { kAccept, kDecline, kCancel, kRemove };
// Answers a request from `xuid` (kAccept, kDecline), takes back your own request to `xuid` (kCancel) or ends a
// friendship (kRemove).
ActionResult AnswerFriend(HttpTransport& transport, const std::string& base_url, const std::string& token,
                          FriendAction action, std::string_view xuid);

enum class UploadResult {
  kOk,
  kRetry,     // no connection, a busy or failing server: try again later
  kRejected,  // the server refuses this token or request; trying again cannot help
};

UploadResult PostScores(HttpTransport& transport, const std::string& base_url, const std::string& token,
                        const std::map<uint32_t, int64_t>& scores, std::string* message = nullptr);

enum class ReplayUploadResult {
  kOk,
  kRetry,     // no connection, a busy or failing server: try again later
  kSkip,      // the server has no use for this file now (it holds another score): leave it, go on
  kOutdated,  // refused because the game is too old: leave the file, go on
  kRefused,   // refused for another reason: leave the file, go on
  kRejected,  // the server refuses this token; trying again cannot help
};

// Sends the replay file of one mode (PUT /v1/replay/<view>). `score` is the score in the file's header; the server
// accepts the file only while it holds exactly that score for the player.
ReplayUploadResult PutReplay(HttpTransport& transport, const std::string& base_url, const std::string& token,
                             uint32_t view, int64_t score, const std::string& file, std::string* message = nullptr);

enum class ReplayFetch {
  kOk,
  kMissing,   // the server has no replay for that player and mode (any more)
  kRetry,     // no connection, a busy or failing server
  kRejected,  // the server refuses this token
};

struct FetchedReplay {
  ReplayFetch result = ReplayFetch::kRetry;
  std::string file;     // the bytes of the .gw2r file when result is kOk
  std::string message;  // a short reason otherwise
};

// Downloads the replay of a player's best run in a mode (GET /v1/replay/<xuid>/<view>). `xuid` is the server's id of the
// player, 16 hex digits. The bytes are not checked here: the viewer decodes them completely before it plays anything.
FetchedReplay GetReplay(HttpTransport& transport, const std::string& base_url, const std::string& token,
                        std::string_view xuid, uint32_t view);

enum class ReportResult {
  kOk,        // the server noted the report (or had it already)
  kStale,     // there is no such replay now, or it was replaced since: nothing to report
  kRetry,     // no connection, a busy or failing server
  kRejected,  // the server refuses this token
};

// Reports the replay of a player's run: `score` is the score of the replay that was watched.
ReportResult ReportReplay(HttpTransport& transport, const std::string& base_url, const std::string& token,
                          std::string_view xuid, uint32_t view, int64_t score);

// A short, plain sentence for the launcher.
std::string DescribeError(AccountError error);

// Delay before retry number `attempt` (0 is the first retry): doubles from `first_ms` up to `max_ms`.
int RetryDelayMs(int attempt, int first_ms, int max_ms);

// -- The background upload of the player's clean best scores.

struct ClientConfig {
  std::string url;    // normalized
  std::string token;
};

// A saved replay that has not been uploaded yet.
struct PendingReplay {
  uint32_t view = 0;
  int64_t score = 0;  // the score in the file's header
  std::string file;   // the bytes of the .gw2r file
  bool older_game = false;  // recorded by an older version than this one, so an update does not help it
};

// Why the server did not accept a score's replay, for the notice in the game.
enum class ReplayRefusal {
  kOutdated,  // the game must be updated
  kOther,
};

// How the client finds its replays. Both run on the worker thread.
struct ReplayHooks {
  std::function<std::vector<PendingReplay>()> pending;       // the saved replays the server has not taken yet
  std::function<void(uint32_t view, int64_t score)> sent;    // the server took this one
  std::function<void(const PendingReplay&, ReplayRefusal)> refused = {};  // the server refused this one, at every try
};

// One more thing to send with every pass, after the scores and replays (the account's progress, see live_answers.cpp).
// Returns kOk when there was nothing to send or nothing more can be done about it, kRetry to be asked again later.
using ExtraUpload = std::function<UploadResult(HttpTransport&, const ClientConfig&, std::string* why)>;

struct ClientTiming {
  int first_retry_ms = 15000;
  int max_retry_ms = 15 * 60 * 1000;
};

// Uploads the scores the snapshot returns whenever they may have changed: once at start, then after every
// ScoresChanged(). The server keeps only the better value, so an upload is safe to repeat. After the scores the
// saved replays follow (ReplayHooks), so a replay never reaches the server before the score it belongs to. A server that cannot be
// reached is retried with growing pauses; a rejected token ends the uploads for this run. The game's threads only
// ever call ScoresChanged(), which never blocks on the network.
class OnlineClient {
 public:
  using Snapshot = std::function<std::map<uint32_t, int64_t>()>;
  using Log = std::function<void(const std::string&)>;

  // `on_uploaded` runs on the worker thread after every upload the server accepted.
  OnlineClient(ClientConfig config, std::unique_ptr<HttpTransport> transport, Snapshot snapshot, Log log,
               ClientTiming timing = {}, std::function<void()> on_uploaded = {}, ReplayHooks replays = {},
               ExtraUpload extra = {});
  ~OnlineClient();
  OnlineClient(const OnlineClient&) = delete;
  OnlineClient& operator=(const OnlineClient&) = delete;

  void ScoresChanged();
  // Something the extra upload covers may have changed: another pass, without giving up a running pause.
  void ExtraChanged();

  // For tests and diagnostics.
  bool Rejected() const;
  int Uploads() const;
  int ReplayUploads() const;

 private:
  void Run();

  ClientConfig config_;
  std::unique_ptr<HttpTransport> transport_;
  Snapshot snapshot_;
  Log log_;
  ClientTiming timing_;
  std::function<void()> on_uploaded_;
  ReplayHooks replays_;
  ExtraUpload extra_;

  mutable std::mutex mutex_;
  std::condition_variable wake_;
  bool stop_ = false;
  bool dirty_ = true;  // the first pass uploads everything the snapshot holds
  bool nudged_ = false;
  bool rejected_ = false;
  int uploads_ = 0;
  int replay_uploads_ = 0;
  std::thread worker_;
};

}  // namespace gw2::online
