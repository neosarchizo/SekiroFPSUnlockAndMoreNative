#include "startup.h"
#include "MinHook.h"
#include "utils.h"

namespace
{
using UpdateListFn = void (*)(uint8_t *menu, float dt, void *input);
using SelectRowFn = int (*)(void *list, int index);
using ConfirmRowFn = void (*)(void *menu);
using BuildSplashFn = void *(*)(void *out, void *scene, void *movie, float seconds, bool enabled, bool fade);

UpdateListFn fnUpdateList;
SelectRowFn fnSelectRow;
ConfirmRowFn fnConfirmRow;
BuildSplashFn fnBuildSplash;
bool checkedFirstTitle;

constexpr uintptr_t COMMAND_MENU_VTABLE = 0x2AC5AA8;
constexpr uintptr_t CONTINUE_ACTION = 0x2AE05C0;
constexpr uintptr_t NEW_GAME_NO_PROFILES_ACTION = 0x2AE0588;
constexpr uintptr_t NEW_GAME_ACTION = 0x2AE0630;
constexpr size_t ROW_SIZE = 0x1D0;
constexpr size_t ROW_ACTION = 0xF8;
constexpr size_t LIST_CONTROL = 0xAF0;
constexpr size_t SELECTED_ROW = LIST_CONTROL + 0xF4;

void UpdateList(uint8_t *menu, float dt, void *input)
{
  fnUpdateList(menu, dt, input);
  if (checkedFirstTitle || *reinterpret_cast<uintptr_t *>(menu) != GetAbsoluteAddress(COMMAND_MENU_VTABLE))
    return;

  // This vector is built by the title menu. The game only includes Continue
  // when E651A0 accepts the last-played profile (the index in GameDataMan).
  auto begin = *reinterpret_cast<uintptr_t *>(menu + 0x1258);
  auto end = *reinterpret_cast<uintptr_t *>(menu + 0x1260);
  if (!begin || end <= begin || end - begin > 32 * ROW_SIZE || (end - begin) % ROW_SIZE)
    return;

  int continueIndex = -1;
  bool title = false;
  for (size_t index = 0; index < (end - begin) / ROW_SIZE; ++index)
  {
    auto action = *reinterpret_cast<const uintptr_t *const *>(begin + index * ROW_SIZE + ROW_ACTION);
    if (!action)
      continue;
    if (*action == GetAbsoluteAddress(CONTINUE_ACTION))
      continueIndex = static_cast<int>(index);
    else if (*action == GetAbsoluteAddress(NEW_GAME_ACTION) || *action == GetAbsoluteAddress(NEW_GAME_NO_PROFILES_ACTION))
      title = true;
  }
  if (!title)
    return;
  if (continueIndex < 0)
  {
    checkedFirstTitle = true;
    LogMessage(LogLevel::Info, false, "Auto Continue: the title menu has no last-played profile.");
    return;
  }

  // Use the same input delay and validation as a normal confirm. A selection
  // change uses the game's ListControl setter, including its scrolling state.
  if (!input || !*static_cast<const uint8_t *>(input) || menu[0x438] || *reinterpret_cast<uintptr_t *>(menu + 0x10) ||
      *reinterpret_cast<float *>(menu + 0x2200) < *reinterpret_cast<float *>(menu + 0x1240))
    return;
  checkedFirstTitle = true;
  auto selected = reinterpret_cast<int *>(menu + SELECTED_ROW);
  if (*selected != continueIndex)
    fnSelectRow(menu + LIST_CONTROL, continueIndex);
  if (*selected != continueIndex)
    return LogMessage(LogLevel::Error, false, "Auto Continue: could not select the native Continue row.");
  LogMessage(LogLevel::Info, false, "Auto Continue: confirming the last-played profile.");
  fnConfirmRow(menu);
}

void *SkipLogos(void *out, void *scene, void *movie, float seconds, bool enabled, bool fade)
{
  // The native splash factory already has a flag that skips loading the movie.
  uintptr_t caller = reinterpret_cast<uintptr_t>(__builtin_return_address(0)) - GetAbsoluteAddress(0);
  if (caller == 0xE1B93E || caller == 0xE1B993 || caller == 0xE1B9EA)
    enabled = false;
  return fnBuildSplash(out, scene, movie, seconds, enabled, fade);
}
} // namespace

void InstallLogoSkip()
{
  if (!INTROSKIP_ENABLED)
    return;

  constexpr uint8_t logosBytes[] = {0x40, 0x55, 0x56, 0x57, 0x48, 0x8D, 0x6C, 0x24, 0xC9, 0x48, 0x81, 0xEC};
  LPVOID logos = reinterpret_cast<LPVOID>(GetAbsoluteAddress(0xE1CDB0));
  if (!CodeReady(logos, logosBytes, sizeof(logosBytes)))
    return LogMessage(LogLevel::Error, false, "Skip Logos: unexpected game code.");
  if (MH_CreateHook(logos, reinterpret_cast<LPVOID>(SkipLogos), reinterpret_cast<LPVOID *>(&fnBuildSplash)) != MH_OK ||
      MH_EnableHook(logos) != MH_OK)
    LogMessage(LogLevel::Error, false, "Skip Logos: could not hook the splash sequence.");
  else
    LogMessage(LogLevel::Success, false, "Skip Logos: the game can bypass loading the splash movies.");
}

void InstallAutoContinue()
{
  if (!AUTO_CONTINUE_ENABLED)
    return;

  constexpr uint8_t updateBytes[] = {0x48, 0x8B, 0xC4, 0x55, 0x56, 0x57, 0x48, 0x81};
  constexpr uint8_t selectBytes[] = {0x48, 0x89, 0x5C, 0x24, 0x18, 0x89, 0x54, 0x24, 0x10};
  constexpr uint8_t confirmBytes[] = {0x40, 0x57, 0x48, 0x81, 0xEC, 0xF0, 0x03, 0x00, 0x00};
  LPVOID update = reinterpret_cast<LPVOID>(GetAbsoluteAddress(0xDCA970));
  LPVOID select = reinterpret_cast<LPVOID>(GetAbsoluteAddress(0xC5BA30));
  LPVOID confirm = reinterpret_cast<LPVOID>(GetAbsoluteAddress(0xDCA850));
  if (!CodeReady(update, updateBytes, sizeof(updateBytes)) || !CodeReady(select, selectBytes, sizeof(selectBytes)) ||
      !CodeReady(confirm, confirmBytes, sizeof(confirmBytes)))
    return LogMessage(LogLevel::Error, false, "Auto Continue: unexpected game code.");

  fnSelectRow = reinterpret_cast<SelectRowFn>(select);
  fnConfirmRow = reinterpret_cast<ConfirmRowFn>(confirm);
  if (MH_CreateHook(update, reinterpret_cast<LPVOID>(UpdateList), reinterpret_cast<LPVOID *>(&fnUpdateList)) != MH_OK ||
      MH_EnableHook(update) != MH_OK)
    LogMessage(LogLevel::Error, false, "Auto Continue: could not hook the command menu.");
}
