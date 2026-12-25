// geometry_wars_retro_evolved_2.exe: the name of the program up to 1.6. The updater of those versions starts it after an
// update, and so do old shortcuts. It only starts vector_evolved.exe beside it; the old arguments mean nothing there.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <string>

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
  std::wstring program(32768, L'\0');
  program.resize(GetModuleFileNameW(nullptr, program.data(), DWORD(program.size())));
  const std::wstring folder = program.substr(0, program.find_last_of(L"\\/"));
  program = folder + L"\\vector_evolved.exe";
  std::wstring command = L"\"" + program + L"\"";
  STARTUPINFOW start{sizeof(start)};
  PROCESS_INFORMATION process{};
  if (!CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, folder.c_str(), &start, &process)) {
    MessageBoxW(nullptr, L"vector_evolved.exe is missing. Unpack the whole package again.", L"Vector Evolved", MB_ICONERROR);
    return 1;
  }
  AllowSetForegroundWindow(process.dwProcessId);
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);
  return 0;
}
