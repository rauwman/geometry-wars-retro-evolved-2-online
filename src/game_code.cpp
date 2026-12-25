#include "game_code.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <mutex>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#if defined(_MSC_VER)
#include <intrin.h>
#else
#include <cpuid.h>
#endif

#include "sha256.h"

namespace gw2 {
namespace {

namespace fs = std::filesystem;

#if defined(_WIN32)
constexpr const char* kModuleName = "gw2_game.dll";
constexpr const char* kCompilerName = "gw2cc.exe";
constexpr const char* kGeneratorName = "rexglue.exe";
#else
constexpr const char* kModuleName = "gw2_game.so";
constexpr const char* kCompilerName = "gw2cc";
constexpr const char* kGeneratorName = "rexglue";
#endif

constexpr const char* kManifest = "vector_evolved_manifest.toml";
constexpr const char* kGenerated = "generated/default";
constexpr const char* kPchHeader = "vector_evolved_pch.h";

// Part of the key, so a change here makes the module again. No system headers or libraries: the same result on every
// computer. All paths are relative to the work folder, which also keeps the player's folder names out of the tools.
const std::vector<std::string> kCompile = {
    "clang++",
#if defined(_WIN32)
    "--target=x86_64-w64-windows-gnu",
#else
    "--target=x86_64-linux-gnu", "-fPIC", "-fvisibility=hidden", "-fno-stack-protector",
#endif
    "-std=c++23", "-O3", "-DNDEBUG", "-ffp-contract=off", "-ffreestanding", "-fbuiltin", "-nostdinc", "-nostdlibinc", "-isystem",
    "module/std", "-isystem", "module/include", "-isystem", "module/clang", "-fno-exceptions", "-fno-math-errno",
    "-fasynchronous-unwind-tables", "-fno-threadsafe-statics", "-fno-ident", "-w", "-Imodule", "-Igenerated/default"};
const std::vector<std::string> kLink = {
#if defined(_WIN32)
    "lld-link", "-dll", "-noentry", "-nodefaultlib", "-noimplib", "-Brepro",
#else
    "ld.lld", "-shared", "-nostdlib", "-Bsymbolic", "--gc-sections", "--eh-frame-hdr", "-z", "noexecstack", "--no-undefined",
#endif
};

// True for processors with AVX2, FMA, BMI and MOVBE (x86-64-v3, from about 2013 on) on a system that keeps the wide
// registers.
bool HasModernProcessor() {
  const auto ask = [](unsigned leaf) {
    std::array<unsigned, 4> r{};
#if defined(_MSC_VER)
    __cpuidex(reinterpret_cast<int*>(r.data()), int(leaf), 0);
#else
    __cpuid_count(leaf, 0, r[0], r[1], r[2], r[3]);
#endif
    return r;
  };
  const auto all = [](unsigned value, std::initializer_list<int> bits) {
    return std::ranges::all_of(bits, [value](int bit) { return (value >> bit) & 1; });
  };
  if (ask(0)[0] < 7 || ask(0x80000000u)[0] < 0x80000001u) return false;
  if (!all(ask(1)[2], {0, 9, 12, 13, 19, 20, 22, 23, 27, 28, 29})) return false;  // SSE3 to 4.2, FMA, MOVBE, OSXSAVE, AVX, F16C
  if (!all(ask(7)[1], {3, 5, 8}) || !all(ask(0x80000001u)[2], {0, 5})) return false;  // BMI, AVX2, BMI2; LAHF, LZCNT
#if defined(_MSC_VER)
  const unsigned kept = unsigned(_xgetbv(0));
#else
  unsigned kept = 0, high = 0;
  __asm__("xgetbv" : "=a"(kept), "=d"(high) : "c"(0));
#endif
  return all(kept, {1, 2});
}

// The game multiplies and adds in one step everywhere. Without the processor's own instruction each of these is a call.
// The results are the same bit for bit, so replays play the same on every computer. Tests can ask for the old kind.
const std::vector<std::string>& ProcessorOptions() {
  static const std::vector<std::string> options = [] {
    const char* plain = std::getenv("GW2_TEST_PLAIN_PROCESSOR");
    const bool modern = !(plain && *plain) && HasModernProcessor();
    return std::vector<std::string>{modern ? "-march=x86-64-v3" : "-msse4.1"};
  }();
  return options;
}

std::string ReadFile(const fs::path& file) {
  std::ifstream in(file, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

bool WriteFile(const fs::path& file, const std::string& text) {
  std::ofstream out(file, std::ios::binary | std::ios::trunc);
  out << text;
  out.close();
  return !out.fail();
}

// Removes the folder when the build ends, whatever happened.
struct WorkFolder {
  fs::path path;
  ~WorkFolder() {
    std::error_code ec;
    fs::remove_all(path, ec);
  }
};

#if defined(_WIN32)

std::wstring Wide(const std::string& ascii) { return {ascii.begin(), ascii.end()}; }

// The children end with this program, so a closed launcher leaves no compiler running.
HANDLE KillWithParentJob() {
  static const HANDLE job = [] {
    const HANDLE handle = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(handle, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
    return handle;
  }();
  return job;
}

// Runs a tool in `folder` with its output in `log`. The arguments are this file's own: ASCII, without spaces.
int Run(const fs::path& program, const std::vector<std::string>& args, const fs::path& folder, const fs::path& log,
        const std::atomic<bool>& cancelled, std::string* error) {
  SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
  const HANDLE output = CreateFileW(log.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                    &inherit, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (output == INVALID_HANDLE_VALUE) {
    *error = "cannot write a log file (error " + std::to_string(GetLastError()) + ")";
    return -1;
  }
  std::wstring command = L"\"" + program.wstring() + L"\"";
  for (const std::string& arg : args) command += L" " + Wide(arg);

  // Only this log is handed to the child, not whatever another thread or the program has open for inheriting.
  SIZE_T size = 0;
  InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
  std::vector<std::byte> storage(size);
  STARTUPINFOEXW startup{};
  startup.StartupInfo.cb = sizeof(startup);
  startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
  startup.StartupInfo.hStdOutput = output;
  startup.StartupInfo.hStdError = output;
  startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
  InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &size);
  HANDLE inherited[] = {output};
  UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited, sizeof(inherited),
                            nullptr, nullptr);
  PROCESS_INFORMATION process{};
  const BOOL started = CreateProcessW(
      program.c_str(), command.data(), nullptr, nullptr, TRUE,
      CREATE_NO_WINDOW | CREATE_SUSPENDED | BELOW_NORMAL_PRIORITY_CLASS | EXTENDED_STARTUPINFO_PRESENT, nullptr,
      folder.c_str(), &startup.StartupInfo, &process);
  const DWORD start_error = GetLastError();
  DeleteProcThreadAttributeList(startup.lpAttributeList);
  CloseHandle(output);
  if (!started) {
    *error = "could not be started (error " + std::to_string(start_error) + ")";
    return -1;
  }
  AssignProcessToJobObject(KillWithParentJob(), process.hProcess);
  ResumeThread(process.hThread);
  CloseHandle(process.hThread);
  while (WaitForSingleObject(process.hProcess, 50) == WAIT_TIMEOUT) {
    if (cancelled) TerminateProcess(process.hProcess, 1);
  }
  DWORD code = 1;
  GetExitCodeProcess(process.hProcess, &code);
  CloseHandle(process.hProcess);
  return int(code);
}

#else

int Run(const fs::path& program, const std::vector<std::string>& args, const fs::path& folder, const fs::path& log,
        const std::atomic<bool>& cancelled, std::string* error) {
  std::vector<std::string> words = {program.string()};
  words.insert(words.end(), args.begin(), args.end());
  std::vector<char*> argv;
  for (std::string& word : words) argv.push_back(word.data());
  argv.push_back(nullptr);

  // rexglue finds the runtime library beside the program.
  std::string libraries = "LD_LIBRARY_PATH=" + program.parent_path().string();
  if (const char* current = std::getenv("LD_LIBRARY_PATH"); current && *current) libraries += std::string(":") + current;
  std::vector<char*> environment = {libraries.data()};
  for (char** entry = environ; *entry; ++entry) {
    if (!std::string_view(*entry).starts_with("LD_LIBRARY_PATH=")) environment.push_back(*entry);
  }
  environment.push_back(nullptr);

  posix_spawn_file_actions_t actions;
  posix_spawn_file_actions_init(&actions);
  posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
  posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, log.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
  posix_spawn_file_actions_adddup2(&actions, STDOUT_FILENO, STDERR_FILENO);
  posix_spawn_file_actions_addchdir_np(&actions, folder.c_str());
  pid_t pid = 0;
  const int failure = posix_spawn(&pid, program.c_str(), &actions, nullptr, argv.data(), environment.data());
  posix_spawn_file_actions_destroy(&actions);
  if (failure != 0) {
    *error = "could not be started (error " + std::to_string(failure) + ")";
    return -1;
  }
  int status = 0;
  for (;;) {
    const pid_t done = waitpid(pid, &status, WNOHANG);
    if (done == pid) break;
    if (done < 0 && errno != EINTR) {
      *error = "was lost (error " + std::to_string(errno) + ")";
      return -1;
    }
    if (cancelled) kill(pid, SIGKILL);
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}

#endif

}  // namespace

std::string GameCodeKey(const GameCodePaths& paths) {
  std::error_code ec;
  const fs::path compiler = paths.program / "compiler";
  std::vector<fs::path> files;
  for (fs::recursive_directory_iterator it(compiler, ec), end; !ec && it != end; it.increment(ec)) {
    if (it->is_regular_file(ec)) files.push_back(it->path());
  }
  if (ec || files.empty()) return {};
  files.push_back(paths.program / kGeneratorName);
  std::sort(files.begin(), files.end());

  std::string all;
  const auto add = [&all](const std::string& text) { all += text, all += '\n'; };
  for (const auto* list : {&kCompile, &ProcessorOptions(), &kLink}) {
    for (const std::string& word : *list) add(word);
  }
  add(paths.xex);
  for (const fs::path& file : files) {
    const std::u8string name = fs::relative(file, paths.program, ec).generic_u8string();
    add(std::string(name.begin(), name.end()));
    const auto size = fs::file_size(file, ec);
    add(std::to_string(size));
    // The two programs are only compared by size: reading 60 MB at every start would be felt.
    if (size < (1u << 20)) add(ReadFile(file));
  }
  return HexText(Sha256(all)).substr(0, 16);
}

bool IsSupportedGame(const std::string& xex) {
  return HexText(Sha256(xex)) == "6d5d9980a1d17dc74b9ccf540cec16c2e144e7cee3a74938e78c237b8aceeb88";
}

fs::path GameCodeFile(const GameCodePaths& paths, const std::string& key) { return paths.cache / key / kModuleName; }

GameCodeResult BuildGameCode(const GameCodePaths& paths, const std::function<bool(size_t, size_t)>& progress,
                             unsigned jobs) {
  GameCodeResult result;
  const auto fail = [&result](std::string detail) {
    result.status = GameCodeStatus::kFailed;
    result.detail = std::move(detail);
    return result;
  };
  const std::string key = GameCodeKey(paths);
  if (key.empty()) return fail("the compiler folder is missing");

  std::error_code ec;
  fs::create_directories(paths.cache, ec);
  // Left behind when the computer or the program went down during a build.
  for (fs::directory_iterator it(paths.cache, ec), end; !ec && it != end; it.increment(ec)) {
    std::error_code ignored;
    if (it->path().filename().string().starts_with("build-") &&
        fs::file_time_type::clock::now() - it->last_write_time(ignored) > std::chrono::hours(1)) {
      fs::remove_all(it->path(), ignored);
    }
  }
#if defined(_WIN32)
  const std::string process = std::to_string(GetCurrentProcessId());
#else
  const std::string process = std::to_string(getpid());
#endif
  const WorkFolder work{fs::absolute(paths.cache, ec) / ("build-" + process)};
  fs::remove_all(work.path, ec);
  for (const char* folder : {"assets", "objects", "logs", kGenerated}) {
    fs::create_directories(work.path / folder, ec);
    if (ec) return fail("cannot create " + std::string(folder) + ": " + ec.message());
  }
  const fs::path compiler = paths.program / "compiler";
  const auto recursive = fs::copy_options::recursive | fs::copy_options::overwrite_existing;
  fs::copy(compiler / "module", work.path / "module", recursive, ec);
  if (!ec) fs::copy_file(compiler / kManifest, work.path / kManifest, ec);
  if (!ec && !WriteFile(work.path / "assets/default.xex", paths.xex)) ec = std::make_error_code(std::errc::io_error);
  if (ec) return fail("cannot copy the sources: " + ec.message());
  // The files in an AppImage are read-only, and rexglue writes its manifest.
  fs::permissions(work.path / kManifest, fs::perms::owner_write, fs::perm_options::add, ec);

  std::atomic<bool> cancelled{false};
  size_t done = 0;
  size_t total = 0;
  const auto report = [&] {
    if (progress && !progress(done, total)) cancelled = true;
    return !cancelled;
  };
  const auto tool_failure = [&work](const std::string& what, int code, const std::string& error, const fs::path& log) {
    if (!error.empty()) return what + " " + error;
    std::string output = ReadFile(work.path / log);
    if (output.size() > 2000) output.resize(2000);
    return what + " failed with exit code " + std::to_string(code) + ": " + output;
  };
  if (!report()) {
    result.status = GameCodeStatus::kCancelled;
    return result;
  }

  std::string error;
  const fs::path generator = fs::absolute(paths.program / kGeneratorName, ec);
  if (const int code = Run(generator, {"codegen", kManifest}, work.path, work.path / "logs/codegen.log", cancelled, &error);
      code != 0 && !cancelled) {
    return fail(tool_failure("the code generator", code, error, "logs/codegen.log"));
  }

  // The generated code includes this header for the whole SDK; the module has its own (gw2_module.h).
  if (!WriteFile(work.path / kGenerated / kPchHeader, "#include \"gw2_module.h\"\n")) return fail("cannot write a header");
  struct Source {
    std::string path;
    uintmax_t size;
  };
  std::vector<Source> sources = {{"module/gw2_module.cpp", 0}, {"module/gw2_jump.S", 0}};
  for (fs::directory_iterator it(work.path / kGenerated, ec), end; !ec && it != end; it.increment(ec)) {
    const std::string name = it->path().filename().string();
    if (name.ends_with(".cpp") && (name.find("_recomp.") != std::string::npos || name.ends_with("_init.cpp"))) {
      sources.push_back({std::string(kGenerated) + "/" + name, it->file_size(ec)});
    }
  }
  if (!cancelled && sources.size() < 3) return fail("the code generator wrote no code");
  // The largest first: the last one to finish decides how long it takes.
  std::stable_sort(sources.begin(), sources.end(), [](const Source& a, const Source& b) { return a.size > b.size; });
  total = sources.size() + 2;
  done = 1;
  report();

  if (jobs == 0) jobs = std::clamp(std::thread::hardware_concurrency(), 1u, 16u);
  const fs::path tool = fs::absolute(compiler / kCompilerName, ec);
  std::atomic<size_t> next{0};
  std::atomic<size_t> compiled{0};
  std::atomic<bool> stop{false};
  std::mutex mutex;
  std::string first_failure;
  std::vector<std::thread> workers;
  for (unsigned i = 0; i < std::min<size_t>(jobs, sources.size()); ++i) {
    workers.emplace_back([&] {
      for (size_t index; !stop && (index = next++) < sources.size();) {
        const std::string number = std::to_string(index);
        std::vector<std::string> args = kCompile;
        args.insert(args.end(), ProcessorOptions().begin(), ProcessorOptions().end());
        // Here memcpy and the like are defined; they must not be turned into calls to themselves.
        if (sources[index].path.ends_with("gw2_module.cpp")) args.push_back("-fno-builtin");
        for (const std::string& arg : {std::string("-c"), sources[index].path, std::string("-o"), "objects/" + number + ".o"}) {
          args.push_back(arg);
        }
        std::string start_error;
        const std::string log = "logs/" + number + ".log";
        const int code = Run(tool, args, work.path, work.path / log, stop, &start_error);
        if (code != 0 && !stop.exchange(true)) {
          const std::lock_guard lock(mutex);
          first_failure = tool_failure("compiling " + sources[index].path, code, start_error, log);
        }
        ++compiled;
      }
    });
  }
  while (!stop && compiled < sources.size()) {
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    done = 1 + compiled;
    if (!report()) stop = true;
  }
  for (std::thread& worker : workers) worker.join();
  if (cancelled) {
    result.status = GameCodeStatus::kCancelled;
    return result;
  }
  if (!first_failure.empty()) return fail(first_failure);

  std::vector<std::string> link = kLink;
#if defined(_WIN32)
  link.push_back(std::string("-out:") + kModuleName);
#else
  link.push_back("-o");
  link.push_back(kModuleName);
#endif
  for (size_t i = 0; i < sources.size(); ++i) link.push_back("objects/" + std::to_string(i) + ".o");
  if (const int code = Run(tool, link, work.path, work.path / "logs/link.log", cancelled, &error); code != 0) {
    return fail(tool_failure("linking", code, error, "logs/link.log"));
  }

  const fs::path target = GameCodeFile(paths, key);
  fs::create_directories(target.parent_path(), ec);
  // The antivirus scanner can hold a freshly written file for a moment.
  for (int attempt = 0; attempt < 10; ++attempt) {
    fs::rename(work.path / kModuleName, target, ec);
    // Another copy of the program may have made the same module meanwhile and have it open.
    if (std::error_code ignored; !ec || fs::exists(target, ignored)) break;
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
  }
  if (ec && !fs::exists(target)) return fail("cannot put the module in place: " + ec.message());
  // Modules of earlier versions. One that another running copy has open stays.
  for (fs::directory_iterator it(paths.cache, ec), end; !ec && it != end; it.increment(ec)) {
    std::error_code ignored;
    const std::string name = it->path().filename().string();
    if (name != key && !name.starts_with("build-")) fs::remove_all(it->path(), ignored);
  }
  done = total;
  report();
  result.status = GameCodeStatus::kBuilt;
  result.file = target;
  return result;
}

}  // namespace gw2
