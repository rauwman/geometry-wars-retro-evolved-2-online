#include "account_sync.h"

#include "online_board.h"

namespace gw2 {

AccountDownload DownloadAccount(online::HttpTransport& transport, const std::string& base_url,
                                const std::string& token, const AccountProgress& mine, bool with_scores) {
  AccountDownload out;
  online::ProgressResult progress = online::SyncProgress(transport, base_url, token, mine);
  out.complete = progress.ok();
  out.progress = std::move(progress.progress);
  out.message = std::move(progress.message);
  // Without a connection or with a refused key the second request would fail as well.
  if (!with_scores || progress.error == online::AccountError::kUnreachable ||
      progress.error == online::AccountError::kBadToken) {
    return out;
  }
  const online::FetchResult result = online::FetchBoards(transport, base_url, token, {});
  out.boards = result.kind == online::FetchKind::kUpdated && result.snapshot != nullptr;
  if (!out.boards) {
    out.message = result.message;
    return out;
  }
  for (const auto& [view, board] : result.snapshot->views) {
    if (board.mine && board.mine->score > 0) out.scores[view] = board.mine->score;
  }
  return out;
}

}  // namespace gw2
