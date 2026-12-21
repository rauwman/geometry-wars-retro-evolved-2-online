#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>

#include "account_progress.h"

namespace gw2 {

// The server's copy of an account's save.
struct AccountDownload {
  bool complete = false;               // `progress` is the server's, with the sent one in it
  AccountProgress progress;
  bool boards = false;                 // `scores` were asked for and came
  std::map<uint32_t, int64_t> scores;  // the own best per leaderboard view
  std::string message;                 // why something is missing
};

// Sends `mine` and gets the server's copy. The scores take a second request; accounts from before the server kept
// progress have only those, and they show which modes were open. Blocks, so it belongs on a worker thread.
AccountDownload DownloadAccount(online::HttpTransport& transport, const std::string& base_url,
                                const std::string& token, const AccountProgress& mine, bool with_scores);

// What the launcher needs from the program to keep the signed-in account's save on this PC and the server's together.
// All of it runs on the UI thread and before the game starts.
struct AccountSaves {
  struct Local {
    AccountProgress progress;
    bool first_time = false;  // this PC never had the server's copy of the account
  };
  // Switches the saves to the signed-in account, or back to the ones without an account. Nothing when signed out.
  std::function<std::optional<Local>()> open;
  // Adds what is missing here. Takes nothing away.
  std::function<bool(const AccountDownload&)> add;
  // "Restore from server": the server's scores replace the ones here, the rest is added.
  std::function<bool(const AccountDownload&)> restore;
};

}  // namespace gw2
