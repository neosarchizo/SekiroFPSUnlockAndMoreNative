#include "quit.h"
#include "MinHook.h"
#include "lang.h"
#include "strings.h"
#include "utils.h"

#include <atomic>

namespace
{
constexpr uintptr_t EMPTY_JOB = 0xDDC5E0;
constexpr uintptr_t CRASH_NOTICE = 0xDF4C40;
constexpr uintptr_t IN_GAME_OPTIONS_CALLER = 0xCDFF4D;
constexpr uintptr_t OPTIONS_LIST_CALLER = 0xCB6F3A;
constexpr uintptr_t QUIT_CONFIRM = 0xDE9D40;
constexpr uintptr_t QUIT_CONFIRM_CALLERS[] = {0xCC3A2A, 0xDD6D0F};
constexpr uintptr_t QUIT_ACTION_VTABLE = 0x2AC7520;
constexpr uintptr_t RUN_JOB_ACTION_VTABLE = 0x2B0B018;
constexpr size_t ROW_SIZE = 0x1D0;
constexpr size_t ROW_ACTION = 0xF8;
constexpr size_t ROW_TITLE = 0x50;
constexpr size_t ROW_HELP = 0x88;
constexpr size_t MAX_OPTION_ROWS = 10;

struct Callback
{
  uintptr_t *vtable;
  void *context;
};

// The game copies both callbacks into a std::function small buffer.
struct GameFunction
{
  Callback storage;
  uint8_t reserved[40];
  Callback *callable;
};
static_assert(sizeof(GameFunction) == 64);

struct CommandRows
{
  void *allocator;
  uintptr_t begin, end, capacity;
};

using EmptyJobFn = void *(*)(void *out);
using NoticeFn = void *(*)(void *state, void *out);
using BuildOptionsFn = void *(*)(uint8_t *menu, void *setting, void *movie, void *callback);
using BuildListFn = void *(*)(void *menu, void *movie, uint8_t *spec);
using BuildTitleFn = void *(*)(void *menu, void *movie);
using ConfirmDialogFn = void *(*)(void *out, void *scene, void *text, void *command);
using CreateActionJobFn = void *(*)(void *out, GameFunction *action, uint64_t result);
using InvokeQuitFn = void *(*)(Callback *action, void *out, void *menu);
using CopyRowFn = void (*)(void *out, const void *row);
using DestroyRowFn = void (*)(void *row);
using PushRowFn = void (*)(CommandRows *rows, const void *row);
using FormatFn = void *(*)(void *holder, const wchar_t *fmt, ...);
using GetDialogManagerFn = void *(*)();
using SetDialogResultFn = void (*)(void *manager, int choice);

EmptyJobFn fnEmptyJob;
NoticeFn fnNotice;
BuildOptionsFn fnBuildOptions;
BuildListFn fnBuildList;
BuildTitleFn fnBuildTitle;
ConfirmDialogFn fnConfirmDialog;
CreateActionJobFn fnCreateActionJob;
CopyRowFn fnCopyRow;
DestroyRowFn fnDestroyRow;
PushRowFn fnPushRow;
FormatFn fnFormat;
GetDialogManagerFn fnGetDialogManager;
SetDialogResultFn fnSetDialogResult;
uintptr_t desktopActionTable[7];
uintptr_t confirmActionTable[7];

thread_local uint8_t *pauseOptions;
thread_local bool desktopAction;
std::atomic_bool quitRequested;

void *SkipStartupNotice(void *state, void *out)
{
  return PRESSSTART_SKIP_ENABLED ? fnEmptyJob(out) : fnNotice(state, out);
}

void *CopyCallback(const Callback *callback, Callback *storage)
{
  if (storage)
    *storage = *callback;
  return storage;
}

void *RunDesktopAction(Callback *callback, void *out, void *menu)
{
  auto nativeAction = reinterpret_cast<const uintptr_t *>(GetAbsoluteAddress(QUIT_ACTION_VTABLE));
  const bool previous = desktopAction;
  desktopAction = true;
  void *result = reinterpret_cast<InvokeQuitFn>(nativeAction[2])(callback, out, menu);
  desktopAction = previous;
  return result;
}

void ConfirmDesktopAction()
{
  // This runs in the original quit sequence at the point the confirmation
  // job would have run. Use the same result setter as choosing Yes.
  fnSetDialogResult(fnGetDialogManager(), 1);
  quitRequested.store(true);
  LogMessage(LogLevel::Info, false, "Quit Game to Desktop: confirmed the native save-and-quit sequence.");
}

void *BuildConfirmation(void *out, void *scene, void *text, void *command)
{
  uintptr_t caller = reinterpret_cast<uintptr_t>(__builtin_return_address(0)) - GetAbsoluteAddress(0);
  if (!desktopAction || (caller != QUIT_CONFIRM_CALLERS[0] && caller != QUIT_CONFIRM_CALLERS[1]))
    return fnConfirmDialog(out, scene, text, command);

  GameFunction action{};
  action.storage.vtable = confirmActionTable + 1;
  action.callable = &action.storage;
  return fnCreateActionJob(out, &action, 2); // completed job, after invoking the callback
}

void BuildCallbackTable(uintptr_t (&table)[7], uintptr_t nativeVtable, uintptr_t invoke)
{
  auto original = reinterpret_cast<const uintptr_t *>(GetAbsoluteAddress(nativeVtable));
  std::copy_n(original - 1, 7, table); // include the native RTTI pointer
  table[1] = table[2] = reinterpret_cast<uintptr_t>(CopyCallback);
  table[3] = invoke;
}

void ReplaceLabel(uint8_t *holder, const wchar_t *text)
{
  // Native text holders contain a heap-backed wide string when capacity >= 8.
  if (*reinterpret_cast<size_t *>(holder + 40) >= 8)
  {
    auto heap = *reinterpret_cast<void **>(holder + 8);
    auto vtable = *reinterpret_cast<uintptr_t **>(heap);
    reinterpret_cast<void (*)(void *, void *)>(vtable[13])(heap, *reinterpret_cast<void **>(holder + 16));
  }
  fnFormat(holder, L"%s", text);
}

void InsertDesktopRow(uint8_t *options, CommandRows &rows)
{
  if (!rows.begin || rows.end < rows.begin || rows.end > rows.capacity || (rows.end - rows.begin) % ROW_SIZE)
    return;
  size_t count = (rows.end - rows.begin) / ROW_SIZE;
  if (count >= MAX_OPTION_ROWS)
    return;

  auto optionIds = reinterpret_cast<int *>(options + 0x1308);
  size_t index = 0;
  for (; index < count; ++index)
  {
    auto row = reinterpret_cast<uint8_t *>(rows.begin + index * ROW_SIZE);
    auto action = *reinterpret_cast<Callback **>(row + ROW_ACTION);
    if (optionIds[index] == 5 && action && reinterpret_cast<uintptr_t>(action->vtable) == GetAbsoluteAddress(QUIT_ACTION_VTABLE))
      break;
  }
  if (index == count)
    return;

  alignas(16) uint8_t desktopRow[ROW_SIZE]{};
  auto quit = reinterpret_cast<uint8_t *>(rows.begin + index * ROW_SIZE);
  fnCopyRow(desktopRow, quit);
  (*reinterpret_cast<Callback **>(desktopRow + ROW_ACTION))->vtable = desktopActionTable + 1;
  Lang language = GameLanguage();
  ReplaceLabel(desktopRow + ROW_TITLE, str::QuitToDesktop[language].c_str());
  ReplaceLabel(desktopRow + ROW_HELP,
               language == KO ? L"진행 상황을 저장하고 게임을 완전히 종료합니다." : L"Save progress and quit to the desktop.");

  // The list owns strings and std::function captures. Use the game's copy,
  // destructor and push operations to insert the row before any following options.
  alignas(16) uint8_t tail[MAX_OPTION_ROWS - 1][ROW_SIZE]{};
  const size_t afterQuit = index + 1;
  for (size_t i = afterQuit; i < count; ++i)
  {
    auto row = reinterpret_cast<uint8_t *>(rows.begin + i * ROW_SIZE);
    fnCopyRow(tail[i - afterQuit], row);
    fnDestroyRow(row);
  }
  rows.end = rows.begin + afterQuit * ROW_SIZE;
  fnPushRow(&rows, desktopRow);
  fnDestroyRow(desktopRow);
  for (size_t i = afterQuit; i < count; ++i)
  {
    fnPushRow(&rows, tail[i - afterQuit]);
    fnDestroyRow(tail[i - afterQuit]);
  }
  std::move_backward(optionIds + afterQuit, optionIds + count, optionIds + count + 1);
  optionIds[afterQuit] = optionIds[index]; // use Quit Game's native options panel behavior
}

void *BuildOptionList(void *menu, void *movie, uint8_t *spec)
{
  uintptr_t caller = reinterpret_cast<uintptr_t>(__builtin_return_address(0)) - GetAbsoluteAddress(0);
  if (pauseOptions && caller == OPTIONS_LIST_CALLER)
    InsertDesktopRow(pauseOptions, *reinterpret_cast<CommandRows *>(spec + 0x28));
  return fnBuildList(menu, movie, spec);
}

void *BuildPauseOptions(uint8_t *menu, void *setting, void *movie, void *callback)
{
  uintptr_t caller = reinterpret_cast<uintptr_t>(__builtin_return_address(0)) - GetAbsoluteAddress(0);
  auto previous = pauseOptions;
  pauseOptions = caller == IN_GAME_OPTIONS_CALLER ? menu : nullptr;
  void *result = fnBuildOptions(menu, setting, movie, callback);
  pauseOptions = previous;
  return result;
}

void *BuildTitle(void *menu, void *movie)
{
  void *result = fnBuildTitle(menu, movie);
  // TitleTopDialog is constructed again once the game's quit sequence has
  // returned to title. A viewport update alone can also happen on resize.
  if (quitRequested.exchange(false))
  {
    HWND window = GetGameWindow();
    LogMessage(LogLevel::Info, false, "Quit Game to Desktop: the game returned to title after saving.");
    if (!window || !PostMessageW(window, WM_CLOSE, 0, 0))
      LogMessage(LogLevel::Error, false, "Quit Game to Desktop: could not close the game window (error %lu).", GetLastError());
  }
  return result;
}

struct GameCode
{
  uintptr_t rva;
  std::initializer_list<uint8_t> bytes;

  LPVOID Address() const { return reinterpret_cast<LPVOID>(GetAbsoluteAddress(rva)); }
  bool Matches() const { return CodeReady(Address(), bytes.begin(), bytes.size()); }

  template <typename Fn>
  bool Bind(Fn &fn) const
  {
    if (!Matches())
      return false;
    fn = reinterpret_cast<Fn>(Address());
    return true;
  }

  template <typename Fn>
  bool Hook(Fn detour, Fn &original) const
  {
    return Matches() &&
           MH_CreateHook(Address(), reinterpret_cast<LPVOID>(detour), reinterpret_cast<LPVOID *>(&original)) == MH_OK &&
           MH_EnableHook(Address()) == MH_OK;
  }
};
} // namespace

void InstallStartupNoticeHook()
{
  const GameCode empty{EMPTY_JOB, {0x48, 0x89, 0x4C, 0x24, 0x08, 0x53, 0x48, 0x83, 0xEC, 0x30}};
  const GameCode notice{CRASH_NOTICE, {0x40, 0x55, 0x56, 0x57, 0x48, 0x8D, 0x6C, 0x24, 0xB9, 0x48, 0x81, 0xEC}};
  if (!empty.Bind(fnEmptyJob) || !notice.Hook(SkipStartupNotice, fnNotice))
    LogMessage(LogLevel::Error, false, "Skip Press Any Button: startup notice hook unavailable.");
}

void InstallQuitHooks()
{
  const GameCode copy{0xC5F680, {0x48, 0x89, 0x4C, 0x24, 0x08, 0x55, 0x56, 0x57}};
  const GameCode destroy{0xC608B0, {0x48, 0x89, 0x4C, 0x24, 0x08, 0x57, 0x48, 0x83}};
  const GameCode push{0xC64AD0, {0x40, 0x57, 0x48, 0x83, 0xEC, 0x30, 0x48, 0xC7}};
  const GameCode format{0xC7A520, {0x48, 0x89, 0x54, 0x24, 0x10, 0x4C, 0x89, 0x44, 0x24, 0x18}};
  const GameCode createJob{0x8C40E0, {0x4C, 0x89, 0x44, 0x24, 0x18, 0x55, 0x56, 0x57}};
  const GameCode dialogManager{0x8C5EF0, {0x48, 0x8B, 0x05, 0x11, 0x15, 0x4A, 0x03, 0x48, 0x8B, 0x80, 0xB0, 0x1F}};
  const GameCode dialogResult{0x8B6B90, {0x89, 0x51, 0x18, 0xB9, 0x66, 0x00, 0x00, 0x00}};
  const GameCode confirmation{QUIT_CONFIRM, {0x40, 0x53, 0x57, 0xB8, 0xB8, 0x10, 0x00, 0x00}};
  const GameCode options{0xCB5E30, {0x40, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55}};
  const GameCode list{0xCBAA70, {0x4C, 0x8B, 0xDC, 0x55, 0x56, 0x57, 0x48, 0x81}};
  const GameCode title{0xD24140, {0x48, 0x89, 0x4C, 0x24, 0x08, 0x56, 0x57, 0x41, 0x56}};

  if (!copy.Bind(fnCopyRow) || !destroy.Bind(fnDestroyRow) || !push.Bind(fnPushRow) || !format.Bind(fnFormat) ||
      !createJob.Bind(fnCreateActionJob) || !dialogManager.Bind(fnGetDialogManager) || !dialogResult.Bind(fnSetDialogResult))
    return LogMessage(LogLevel::Error, false, "Quit Game to Desktop: unexpected game code.");

  BuildCallbackTable(desktopActionTable, QUIT_ACTION_VTABLE, reinterpret_cast<uintptr_t>(RunDesktopAction));
  BuildCallbackTable(confirmActionTable, RUN_JOB_ACTION_VTABLE, reinterpret_cast<uintptr_t>(ConfirmDesktopAction));
  if (title.Hook(BuildTitle, fnBuildTitle) && confirmation.Hook(BuildConfirmation, fnConfirmDialog) && options.Hook(BuildPauseOptions, fnBuildOptions) &&
      list.Hook(BuildOptionList, fnBuildList))
    LogMessage(LogLevel::Success, false, "Quit Game to Desktop hooks installed.");
  else
    LogMessage(LogLevel::Error, false, "Quit Game to Desktop: could not hook the pause menu.");
}
