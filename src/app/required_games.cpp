#include "required_games.h"

#include "../assets/game_folders.h"
#include "../core/branding.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commctrl.h>
#include <objbase.h>
#include <shobjidl.h>

#include <cstdlib>
#include <filesystem>
#include <thread>
#include <vector>

namespace turncoat::app {

namespace {

using assets::GameFolder;
using assets::OwnGame;
using assets::OwnGames;

constexpr int kChooseTc2 = 101;
constexpr int kChooseTc = 102;

// Task dialogs come with version 6 of the common controls. A program without a manifest gets that version by borrowing the
// manifest of the shell for as long as this lives.
class NewControls {
public:
    NewControls()
    {
        wchar_t system[MAX_PATH] = {};
        GetSystemDirectoryW(system, MAX_PATH);
        const std::wstring shell = std::wstring(system) + L"\\shell32.dll";
        ACTCTXW want{};
        want.cbSize = sizeof(want);
        want.dwFlags = ACTCTX_FLAG_RESOURCE_NAME_VALID | ACTCTX_FLAG_ASSEMBLY_DIRECTORY_VALID;
        want.lpSource = shell.c_str();
        want.lpAssemblyDirectory = system;
        want.lpResourceName = MAKEINTRESOURCEW(124);
        context_ = CreateActCtxW(&want);
        active_ = context_ != INVALID_HANDLE_VALUE && ActivateActCtx(context_, &cookie_);
        if (active_) controls_ = LoadLibraryW(L"comctl32.dll");
        if (controls_) show = reinterpret_cast<decltype(&TaskDialogIndirect)>(GetProcAddress(controls_, "TaskDialogIndirect"));
    }
    ~NewControls()
    {
        if (controls_) FreeLibrary(controls_);
        if (active_) DeactivateActCtx(0, cookie_);
        if (context_ != INVALID_HANDLE_VALUE) ReleaseActCtx(context_);
    }
    NewControls(const NewControls&) = delete;
    NewControls& operator=(const NewControls&) = delete;

    decltype(&TaskDialogIndirect) show = nullptr;

private:
    HANDLE context_ = INVALID_HANDLE_VALUE;
    ULONG_PTR cookie_ = 0;
    bool active_ = false;
    HMODULE controls_ = nullptr;
};

HRESULT CALLBACK OnWindow(HWND window, UINT what, WPARAM w, LPARAM, LONG_PTR seconds)
{
    if (what == TDN_CREATED) SetForegroundWindow(window);
    if (what == TDN_TIMER && seconds > 0 && w >= static_cast<WPARAM>(seconds) * 1000u) SendMessageW(window, TDM_CLICK_BUTTON, IDCANCEL, 0);
    return S_OK;
}

// What the player answers: kChooseTc2, kChooseTc or something else for quitting
int Ask(const NewControls& controls, const OwnGames& games, const std::wstring& title, const std::wstring& text, const std::wstring& more)
{
    std::vector<TASKDIALOG_BUTTON> buttons;
    std::wstring words[2];
    for (const GameFolder* g : { &games.tc2, &games.tc }) {
        if (g->Ready()) continue;
        std::wstring& w = words[buttons.size()];
        w = L"Choose the folder of " + std::wstring(assets::GameName(g->game));
        buttons.push_back({ g->game == OwnGame::Turncoat ? kChooseTc2 : kChooseTc, w.c_str() });
    }
    const int first = buttons.front().nButtonID;
    if (!controls.show) {
        const std::wstring all = title + L"\n\n" + text + L"\n\n" + more + L"\n\n" + words[0] + L" now?";
        return MessageBoxW(nullptr, all.c_str(), L"" TURNCOAT_PRODUCT_NAME_UPPER, MB_YESNO | MB_ICONWARNING | MB_SETFOREGROUND) == IDYES ? first : IDCANCEL;
    }
    buttons.push_back({ IDCANCEL, L"Quit" });

    char* seconds = nullptr;
    size_t n = 0;
    _dupenv_s(&seconds, &n, "TURNCOAT_WINDOW_SECONDS");
    TASKDIALOGCONFIG c{};
    c.cbSize = sizeof(c);
    c.dwFlags = TDF_USE_COMMAND_LINKS | TDF_ALLOW_DIALOG_CANCELLATION | TDF_EXPANDED_BY_DEFAULT | TDF_SIZE_TO_CONTENT | TDF_CALLBACK_TIMER;
    c.pszWindowTitle = L"" TURNCOAT_PRODUCT_NAME_UPPER;
    c.pszMainIcon = TD_WARNING_ICON;
    c.pszMainInstruction = title.c_str();
    c.pszContent = text.c_str();
    c.pszExpandedInformation = more.empty() ? nullptr : more.c_str();
    c.pButtons = buttons.data();
    c.cButtons = static_cast<UINT>(buttons.size());
    c.nDefaultButton = first;
    c.pfCallback = OnWindow;
    c.lpCallbackData = seconds ? std::atoi(seconds) : 0;
    std::free(seconds);
    int answer = IDCANCEL;
    return SUCCEEDED(controls.show(&c, &answer, nullptr, nullptr)) ? answer : IDCANCEL;
}

// The folder dialog of Windows. Empty: the player went back.
std::filesystem::path ChooseFolder(OwnGame game)
{
    std::filesystem::path chosen;
    IFileOpenDialog* dialog = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(FileOpenDialog), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) return chosen;
    FILEOPENDIALOGOPTIONS options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR | FOS_DONTADDTORECENT);
    dialog->SetTitle((L"Choose the folder of " + std::wstring(assets::GameName(game))).c_str());
    IShellItem* item = nullptr;
    if (SUCCEEDED(dialog->Show(nullptr)) && SUCCEEDED(dialog->GetResult(&item))) {
        PWSTR path = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
            chosen = path;
            CoTaskMemFree(path);
        }
        item->Release();
    }
    dialog->Release();
    return chosen;
}

std::wstring Advice(const OwnGames& games)
{
    const bool no2 = games.tc2.folder.empty(), no3 = games.tc.folder.empty();
    const std::wstring again = L" and start " TURNCOAT_PRODUCT_NAME L" again.";
    if (no2 && no3) {
        return L"If they are installed in other folders, choose those folders here. If they are not installed, install them from your own copies" + again;
    }
    if (no2 || no3) {
        return L"If " + std::wstring(assets::GameName(no2 ? OwnGame::Turncoat : OwnGame::Turncoat)) +
               L" is installed in another folder, choose that folder here. If it is not installed, install it from your own copy" + again;
    }
    return L"Repair the installation, or choose the folder of a complete one here.";
}

// Asks until both games are there or the player quits
void AskForFolders(OwnGames& games)
{
    const NewControls controls;
    std::wstring wrong;
    OwnGame last = OwnGame::Turncoat;
    while (!games.Ready()) {
        const int answer = wrong.empty()
            ? Ask(controls, games, assets::MissingGamesTitle(games), assets::MissingGamesText(games) + L"\n\n" + Advice(games), assets::LookedForText(games))
            : Ask(controls, games, L"This folder cannot be used for " + std::wstring(assets::GameName(last)), wrong, {});
        if (answer != kChooseTc2 && answer != kChooseTc) return;
        last = answer == kChooseTc2 ? OwnGame::Turncoat : OwnGame::Turncoat;
        wrong.clear();
        const std::filesystem::path folder = ChooseFolder(last);
        if (folder.empty()) continue;
        GameFolder found = assets::GameInPickedFolder(last, folder);
        if (found.Ready()) (last == OwnGame::Turncoat ? games.tc2 : games.tc) = std::move(found);
        else wrong = assets::WrongFolderText(found, folder);
    }
}

} // namespace

bool RequireOwnGames(std::string& tc2_root, std::string& tc_root, PathsConfig& ini, bool* chosen)
{
    OwnGames games;
    games.tc2 = assets::FindOwnGame(OwnGame::Turncoat, assets::PathFromArgument(tc2_root), assets::PathFromIni(ini.tc2_root));
    games.tc = assets::FindOwnGame(OwnGame::Turncoat, assets::PathFromArgument(tc_root), assets::PathFromIni(ini.tc_root));
    if (!games.Ready() && chosen) {
        const bool ask2 = !games.tc2.Ready(), ask3 = !games.tc.Ready();
        // A thread of its own: what the windows need of COM and of the screen's scale does not stay behind in the game's thread
        std::thread([&] {
            SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
            const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
            AskForFolders(games);
            if (SUCCEEDED(com)) CoUninitialize();
        }).join();
        const bool new2 = ask2 && games.tc2.Ready(), new3 = ask3 && games.tc.Ready();
        if (new2) ini.tc2_root = assets::PathForIni(games.tc2.folder);
        if (new3) ini.tc_root = assets::PathForIni(games.tc.folder);
        *chosen = new2 || new3;
    }
    assets::SayOwnGames(games);
    tc2_root = games.tc2.root;
    tc_root = games.tc.root;
    return games.Ready();
}

} // namespace turncoat::app
