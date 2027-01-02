#include "Launcher/CardDialog.hpp"

#include <shobjidl.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <memory>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "Content/DataStore.hpp"
#include "Platform/App.hpp"
#include "Platform/Enhancements.hpp"
#include "Platform/Paths.hpp"

namespace VS::Launcher {
namespace {
namespace fs = std::filesystem;
using Game::Save::TransferDirection;
using Microsoft::WRL::ComPtr;

constexpr auto kTitle = L"Transfer saves";
constexpr auto kCardPattern = L"*.srm;*.mcd";
enum Control {
  kImport = 101,
  kExport,
  kCardPath,
  kBrowseCard,
  kSavePath,
  kAssetPath,
  kBrowseAssets,
  kCardLabel,
  kCardFile,
  kNativeLabel,
  kNativeSlot,
  kStatus
};

// A control-free dialog template followed by the standard menu, class, title
// and font fields. MapDialogRect uses this font to size the controls below.
constexpr std::size_t kFontCharacters = std::size(L"Segoe UI");
struct alignas(DWORD) DialogTemplate {
  DLGTEMPLATE header;
  WORD menu;
  WORD window_class;
  WORD title;
  WORD points;
  wchar_t font[kFontCharacters];
};

struct Field {
  int id;
  const wchar_t* type;
  const wchar_t* text;
  DWORD style;
  int x;
  int y;
  int width;
  int height;
};
constexpr DWORD kPath = WS_TABSTOP | WS_BORDER | ES_READONLY | ES_AUTOHSCROLL;
constexpr DWORD kCombo = WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL;
constexpr std::array<Field, 17> kFields{{
    {kImport, L"BUTTON", L"&Import: memory card to native",
     WS_GROUP | WS_TABSTOP | BS_AUTORADIOBUTTON, 12, 9, 158, 14},
    {kExport, L"BUTTON", L"&Export: native to memory card", BS_AUTORADIOBUTTON,
     178, 9, 156, 14},
    {-1, L"STATIC", L"Local memory card (.srm or .mcd)", WS_GROUP, 12, 30, 322,
     11},
    {kCardPath, L"EDIT", L"", kPath, 12, 42, 230, 15},
    {kBrowseCard, L"BUTTON", L"", WS_TABSTOP, 248, 41, 86, 17},
    {-1, L"STATIC", L"Native saves (change the save location in the launcher)",
     0, 12, 65, 322, 11},
    {kSavePath, L"EDIT", L"", kPath, 12, 77, 322, 15},
    {-1, L"STATIC", L"Prepared game assets", 0, 12, 100, 322, 11},
    {kAssetPath, L"EDIT", L"", kPath, 12, 112, 230, 15},
    {kBrowseAssets, L"BUTTON", L"Choose &folder...", WS_TABSTOP, 248, 111, 86,
     17},
    {kCardLabel, L"STATIC", L"", 0, 12, 135, 156, 11},
    {kCardFile, L"COMBOBOX", L"", kCombo, 12, 147, 156, 105},
    {kNativeLabel, L"STATIC", L"", 0, 178, 135, 156, 11},
    {kNativeSlot, L"COMBOBOX", L"", kCombo, 178, 147, 156, 105},
    {kStatus, L"STATIC", L"", 0, 12, 168, 322, 14},
    {IDOK, L"BUTTON", L"", WS_TABSTOP | BS_DEFPUSHBUTTON, 178, 186, 75, 18},
    {IDCANCEL, L"BUTTON", L"Cancel", WS_TABSTOP, 259, 186, 75, 18},
}};

fs::path DefaultAssets(const fs::path& state) {
  std::error_code error;
  const auto prepared = state / "assets";
  if (fs::is_regular_file(prepared / "launcher-assets.json", error) ||
      fs::is_regular_file(prepared / Content::DataStore::ManifestName, error)) {
    return prepared;
  }
  for (auto dir = Platform::ExecutableDir(); !dir.empty();) {
    const auto data = dir / "Native" / "data";
    if (fs::is_regular_file(data / Content::DataStore::ManifestName, error)) {
      return data;
    }
    if (dir == dir.parent_path()) break;
    dir = dir.parent_path();
  }
  return {};
}

void FillSlots(HWND combo, const auto& slots, bool source) {
  SendMessageW(combo, CB_RESETCONTENT, 0, 0);
  for (std::size_t index = 0; index < slots.size(); ++index) {
    const auto text = std::to_wstring(index + 1) +
                      (slots[index] ? L" - Occupied" : L" - Available");
    if (SendMessageW(combo, CB_ADDSTRING, 0,
                     reinterpret_cast<LPARAM>(text.c_str())) < 0) {
      throw std::runtime_error("Cannot display save slots.");
    }
  }
  const auto first = std::ranges::find(slots, source);
  const auto index = first == slots.end() ? 0 : first - slots.begin();
  SendMessageW(combo, CB_SETCURSEL, static_cast<WPARAM>(index), 0);
}

HWND AddField(HWND window, const Field& field) {
  RECT rect{field.x, field.y, field.x + field.width, field.y + field.height};
  MapDialogRect(window, &rect);
  const auto control = CreateWindowExW(
      0, field.type, field.text, WS_VISIBLE | WS_CHILD | field.style, rect.left,
      rect.top, rect.right - rect.left, rect.bottom - rect.top, window,
      reinterpret_cast<HMENU>(static_cast<INT_PTR>(field.id)),
      GetModuleHandleW(nullptr), nullptr);
  if (!control) throw std::runtime_error("Cannot create dialog control.");
  const auto font = SendMessageW(window, WM_GETFONT, 0, 0);
  SendMessageW(control, WM_SETFONT, static_cast<WPARAM>(font), FALSE);
  return control;
}

struct CardDialog {
  HWND window = nullptr;
  Game::Save::CardTransfer request{};
  std::array<bool, Game::Save::kTransferSlots> native_slots{};
  std::array<bool, Game::Save::kTransferCardFiles> card_files{};
  bool new_card = false;

  bool Importing() const {
    return request.direction == TransferDirection::kImport;
  }

  void Build() {
    SetWindowTextW(window, kTitle);
    for (const auto& field : kFields) AddField(window, field);
    SetDlgItemTextW(window, kSavePath, request.saves.c_str());
    SetDlgItemTextW(window, kAssetPath, request.data.c_str());
    CheckRadioButton(window, kImport, kExport, kImport);
    SetDirection(TransferDirection::kImport);
    SetFocus(GetDlgItem(window, kImport));
  }

  int Selected(int id) const {
    const auto index = SendDlgItemMessageW(window, id, CB_GETCURSEL, 0, 0);
    return static_cast<int>(index) + 1;
  }

  bool Ready() {
    request.card_file = Selected(kCardFile);
    request.native_slot = Selected(kNativeSlot);
    const wchar_t* problem = nullptr;
    if (request.card.empty()) {
      problem = Importing() ? L"Open a memory card to choose a save."
                            : L"Choose an existing card or name a new one.";
    } else if (request.card_file == 0 || request.native_slot == 0) {
      problem = L"Choose a card file and a native slot.";
    } else if (Importing() && !card_files.at(request.card_file - 1)) {
      problem = std::ranges::contains(card_files, true)
                    ? L"Choose an occupied card file to import."
                    : L"This card has no saves to import.";
    } else if (!Importing() && !native_slots.at(request.native_slot - 1)) {
      problem = std::ranges::contains(native_slots, true)
                    ? L"Choose an occupied native slot to export."
                    : L"This folder has no native saves to export.";
    } else if (request.data.empty()) {
      problem = L"Choose the folder containing your extracted game assets.";
    }
    const auto notice = new_card ? L"A new memory card will be created."
                                 : L"Close the game and emulator first.";
    SetDlgItemTextW(window, kStatus, problem ? problem : notice);
    EnableWindow(GetDlgItem(window, IDOK), !problem);
    return !problem;
  }

  void ShowCard() {
    SetDlgItemTextW(window, kCardPath, request.card.c_str());
    const auto combo = GetDlgItem(window, kCardFile);
    EnableWindow(combo, !request.card.empty());
    if (request.card.empty()) {
      SendMessageW(combo, CB_RESETCONTENT, 0, 0);
    } else {
      FillSlots(combo, card_files, Importing());
    }
    Ready();
  }

  void SetDirection(TransferDirection direction) {
    request.direction = direction;
    if (Importing() && new_card) {
      request.card.clear();
      new_card = false;
    }
    SetDlgItemTextW(window, kBrowseCard,
                    Importing() ? L"&Open card..." : L"&Choose card...");
    SetDlgItemTextW(window, kCardLabel,
                    Importing() ? L"From: card file" : L"To: card file");
    SetDlgItemTextW(window, kNativeLabel,
                    Importing() ? L"To: native slot (Load menu)"
                                : L"From: native slot (Load menu)");
    SetDlgItemTextW(window, IDOK, Importing() ? L"Import" : L"Export");
    FillSlots(GetDlgItem(window, kNativeSlot), native_slots, !Importing());
    ShowCard();
  }

  void ChooseCard() {
    const auto path = PickPath(
        window, Importing() ? Picker::kFile : Picker::kExportCard, kCardPattern,
        Importing() ? L"Open a memory card"
                    : L"Choose or create a memory card");
    if (path.empty()) return;
    const auto extension = path.extension();
    if (lstrcmpiW(extension.c_str(), L".srm") != 0 &&
        lstrcmpiW(extension.c_str(), L".mcd") != 0) {
      throw std::runtime_error("Select a raw .srm or .mcd memory card.");
    }
    const bool exists = fs::exists(path);
    if (exists) {
      const auto files = Game::Save::CardSlots(path);
      if (!files) throw std::runtime_error(files.error());
      card_files = *files;
    } else if (Importing()) {
      throw std::runtime_error("The selected memory card no longer exists.");
    } else {
      card_files = {};
    }
    request.card = path;
    new_card = !exists;
    ShowCard();
  }

  void Confirm() {
    if (!Ready()) return;
    const auto card = L"card file " + std::to_wstring(request.card_file);
    const auto native = L"native slot " + std::to_wstring(request.native_slot);
    std::wstring prompt = Importing() ? L"Import " + card + L" to " + native
                                      : L"Export " + native + L" to " + card;
    const auto paths = L"\n\nCard: " + request.card.wstring() +
                       L"\nNative saves: " + request.saves.wstring();
    prompt += L"?" + paths +
              L"\n\nClose the game and emulator. Keep a separate backup.";
    if (new_card) {
      prompt += L"\nA new memory card will be created.";
    } else if (!Importing()) {
      prompt += L"\nA new .bak copy will be kept beside the card.";
    }
    if (MessageBoxW(window, prompt.c_str(), kTitle,
                    MB_YESNO | MB_ICONINFORMATION | MB_DEFBUTTON2) != IDYES) {
      return;
    }
    const auto proceed = Game::Save::ConfirmCardDestination(
        request, [&](const std::string& warning) {
          const auto message = Platform::Utf8Path(warning).wstring() + paths;
          return MessageBoxW(
                     window, message.c_str(), L"Overwrite existing save?",
                     MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) == IDYES;
        });
    if (!proceed) throw std::runtime_error(proceed.error());
    if (*proceed) EndDialog(window, IDOK);
  }

  void Command(int id, int notification) {
    if (notification == CBN_SELCHANGE &&
        (id == kNativeSlot || id == kCardFile)) {
      Ready();
    } else if (notification == BN_CLICKED) {
      switch (id) {
        case kImport:
          if (!Importing()) SetDirection(TransferDirection::kImport);
          break;
        case kExport:
          if (Importing()) SetDirection(TransferDirection::kExport);
          break;
        case kBrowseCard:
          ChooseCard();
          break;
        case kBrowseAssets: {
          const auto path = PickPath(window, Picker::kFolder, nullptr,
                                     L"Choose prepared game assets");
          if (!path.empty()) {
            request.data = path;
            SetDlgItemTextW(window, kAssetPath, path.c_str());
            Ready();
          }
          break;
        }
        case IDOK:
          Confirm();
          break;
        case IDCANCEL:
          EndDialog(window, IDCANCEL);
          break;
        default:
          break;
      }
    }
  }
};

INT_PTR CALLBACK CardProcedure(HWND window, UINT message, WPARAM wparam,
                               LPARAM lparam) {
  try {
    if (message == WM_INITDIALOG) {
      auto* dialog = reinterpret_cast<CardDialog*>(lparam);
      SetWindowLongPtrW(window, DWLP_USER, lparam);
      dialog->window = window;
      dialog->Build();
      return FALSE;
    }
    if (message == WM_COMMAND) {
      auto* dialog =
          reinterpret_cast<CardDialog*>(GetWindowLongPtrW(window, DWLP_USER));
      if (dialog) dialog->Command(LOWORD(wparam), HIWORD(wparam));
      return TRUE;
    }
  } catch (const std::exception& error) {
    MessageBoxW(window, Platform::Utf8Path(error.what()).c_str(), kTitle,
                MB_OK | MB_ICONERROR);
    if (message == WM_INITDIALOG) EndDialog(window, IDCANCEL);
    return TRUE;
  }
  return FALSE;
}

constexpr auto kDisplayTitle = L"Enhanced display settings";
struct DisplayDialog {
  fs::path file;
  std::vector<Platform::DisplaySetting> settings;
  static constexpr int kFirstChoice = 201;
  static constexpr int kPitch = 22;

  int FooterTop() const {
    constexpr int kTop = 12;
    return kTop + static_cast<int>(settings.size()) * kPitch;
  }

  SHORT Height() const {
    constexpr int kFooterHeight = 62;
    return static_cast<SHORT>(FooterTop() + kFooterHeight);
  }

  void Build(HWND window) const {
    SetWindowTextW(window, kDisplayTitle);
    constexpr Field kLabel{-1, L"STATIC", L"", SS_CENTERIMAGE, 12, 10, 108, 15};
    constexpr Field kChoice{kFirstChoice, L"COMBOBOX", L"", kCombo,
                            124,          10,          178, 128};
    int row = 0;
    for (const auto& setting : settings) {
      auto label = kLabel;
      auto choice = kChoice;
      const std::wstring title(setting.label.begin(), setting.label.end());
      label.text = title.c_str();
      label.y += row * kPitch;
      choice.y += row * kPitch;
      choice.id += row;
      AddField(window, label);
      const auto combo = AddField(window, choice);
      for (const auto& item : setting.choices) {
        const std::wstring text(item.label.begin(), item.label.end());
        if (SendMessageW(combo, CB_ADDSTRING, 0,
                         reinterpret_cast<LPARAM>(text.c_str())) < 0) {
          throw std::runtime_error("Cannot display a setting.");
        }
      }
      if (SendMessageW(combo, CB_SETCURSEL, setting.selected, 0) == CB_ERR) {
        throw std::runtime_error("Cannot select saved display mode.");
      }
      ++row;
    }
    constexpr std::array<Field, 3> kFooter{{
        {-1, L"STATIC",
         L"Resolution Scaling changes render size, not artwork. Geometry "
         L"Stability reduces wobble. Turn off VSync to unlock FPS.",
         0, 12, 0, 290, 28},
        {IDOK, L"BUTTON", L"Save", WS_TABSTOP | BS_DEFPUSHBUTTON, 146, 33, 75,
         18},
        {IDCANCEL, L"BUTTON", L"Cancel", WS_TABSTOP, 227, 33, 75, 18},
    }};
    for (auto field : kFooter) {
      field.y += FooterTop();
      AddField(window, field);
    }
  }

  void Save(HWND window) {
    int id = kFirstChoice;
    for (auto& setting : settings) {
      const auto selected =
          SendDlgItemMessageW(window, id++, CB_GETCURSEL, 0, 0);
      if (selected == CB_ERR) {
        throw std::runtime_error("Select a value for each setting.");
      }
      setting.selected = static_cast<std::size_t>(selected);
    }
    if (auto saved = Platform::SaveDisplayPreferences(file, settings); !saved) {
      throw std::runtime_error(saved.error());
    }
    EndDialog(window, IDOK);
  }
};

INT_PTR CALLBACK DisplayProcedure(HWND window, UINT message, WPARAM wparam,
                                  LPARAM lparam) {
  try {
    if (message == WM_INITDIALOG) {
      SetWindowLongPtrW(window, DWLP_USER, lparam);
      reinterpret_cast<DisplayDialog*>(lparam)->Build(window);
      SetFocus(GetDlgItem(window, DisplayDialog::kFirstChoice));
      return FALSE;
    }
    if (message == WM_COMMAND) {
      if (LOWORD(wparam) == IDCANCEL) {
        EndDialog(window, IDCANCEL);
        return TRUE;
      }
      if (LOWORD(wparam) == IDOK) {
        auto* dialog = reinterpret_cast<DisplayDialog*>(
            GetWindowLongPtrW(window, DWLP_USER));
        if (dialog) dialog->Save(window);
        return TRUE;
      }
    }
  } catch (const std::exception& error) {
    MessageBoxW(window, Platform::Utf8Path(error.what()).c_str(), kDisplayTitle,
                MB_OK | MB_ICONERROR);
    if (message == WM_INITDIALOG) EndDialog(window, IDCANCEL);
    return TRUE;
  }
  return FALSE;
}
}  // namespace

void EditDisplaySettings(HWND owner, const fs::path& state) {
  const auto file = state / "config" / "enhancements.json";
  auto settings = Platform::LoadDisplayPreferences(file);
  if (!settings) {
    throw std::runtime_error("Display settings not changed. Check " +
                             Platform::PathText(file) + ": " +
                             settings.error());
  }
  DisplayDialog dialog{file, *std::move(settings)};
  const DialogTemplate layout{{WS_POPUP | WS_CAPTION | WS_SYSMENU |
                                   DS_MODALFRAME | DS_CENTER | DS_SETFONT,
                               0, 0, 0, 0, 314, dialog.Height()},
                              0,
                              0,
                              0,
                              9,
                              L"Segoe UI"};
  if (DialogBoxIndirectParamW(GetModuleHandleW(nullptr), &layout.header, owner,
                              DisplayProcedure,
                              reinterpret_cast<LPARAM>(&dialog)) <= 0) {
    throw std::runtime_error("Cannot open display settings.");
  }
}

fs::path PickPath(HWND owner, Picker mode, const wchar_t* pattern,
                  const wchar_t* title) {
  const bool save = mode == Picker::kExportCard;
  ComPtr<IFileDialog> dialog;
  HRESULT result =
      CoCreateInstance(save ? CLSID_FileSaveDialog : CLSID_FileOpenDialog,
                       nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog));
  if (FAILED(result)) {
    throw std::runtime_error("Cannot open the Windows file picker.");
  }
  DWORD options = 0;
  result = dialog->GetOptions(&options);
  options |= FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR | FOS_PATHMUSTEXIST;
  if (save) {
    // Choosing a path must not touch the card. Only an occupied destination
    // file needs replacement consent, after the user chooses the file number.
    options &= ~static_cast<DWORD>(FOS_OVERWRITEPROMPT);
    options |= FOS_NOTESTFILECREATE | FOS_STRICTFILETYPES;
  } else {
    options |= mode == Picker::kFolder ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST;
  }
  if (SUCCEEDED(result)) result = dialog->SetOptions(options);
  if (SUCCEEDED(result) && pattern) {
    const COMDLG_FILTERSPEC filter{pattern, pattern};
    result = dialog->SetFileTypes(1, &filter);
  }
  if (SUCCEEDED(result) && title) result = dialog->SetTitle(title);
  if (SUCCEEDED(result) && save) result = dialog->SetDefaultExtension(L"srm");
  if (SUCCEEDED(result) && save) result = dialog->SetOkButtonLabel(L"Choose");
  if (FAILED(result)) {
    throw std::runtime_error("Cannot configure the file picker.");
  }
  result = dialog->Show(owner);
  if (result == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return {};
  if (FAILED(result)) throw std::runtime_error("The file picker failed.");
  ComPtr<IShellItem> selection;
  PWSTR path = nullptr;
  result = dialog->GetResult(&selection);
  if (SUCCEEDED(result)) {
    result = selection->GetDisplayName(SIGDN_FILESYSPATH, &path);
  }
  if (FAILED(result)) {
    throw std::runtime_error("Cannot read the selected path.");
  }
  const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> selected(
      path, CoTaskMemFree);
  return fs::path(selected.get());
}

std::optional<Game::Save::CardTransfer> ChooseCardTransfer(
    HWND owner, const fs::path& saves, const fs::path& state) {
  constexpr DialogTemplate kDialog{{WS_POPUP | WS_CAPTION | WS_SYSMENU |
                                        DS_MODALFRAME | DS_CENTER | DS_SETFONT,
                                    0, 0, 0, 0, 346, 215},
                                   0,
                                   0,
                                   0,
                                   9,
                                   L"Segoe UI"};
  CardDialog dialog;
  dialog.request.saves = saves;
  dialog.request.data = DefaultAssets(state);
  // Opening the save store creates its directory. Leave new folders untouched
  // until the user actually confirms an import.
  if (fs::exists(saves)) {
    const auto slots = Game::Save::NativeSlots(saves);
    if (!slots) throw std::runtime_error(slots.error());
    dialog.native_slots = *slots;
  }
  const auto result =
      DialogBoxIndirectParamW(GetModuleHandleW(nullptr), &kDialog.header, owner,
                              CardProcedure, reinterpret_cast<LPARAM>(&dialog));
  if (result <= 0) throw std::runtime_error("Cannot open the transfer dialog.");
  if (result != IDOK) return std::nullopt;
  return dialog.request;
}
}  // namespace VS::Launcher
