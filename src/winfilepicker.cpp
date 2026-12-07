#include "winfilepicker.h"

#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QStandardPaths>
#include <QTimer>
#include <QWindow>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shobjidl.h>

#include <string>
#include <vector>

namespace {
template <typename T>
class ComPtr {
public:
    ComPtr() = default;
    ~ComPtr() { reset(); }
    ComPtr(const ComPtr &) = delete;
    ComPtr &operator=(const ComPtr &) = delete;

    T *get() const { return m_ptr; }
    T *operator->() const { return m_ptr; }
    explicit operator bool() const { return m_ptr != nullptr; }
    T **put() {
        reset();
        return &m_ptr;
    }
    void reset() {
        if (m_ptr) {
            m_ptr->Release();
            m_ptr = nullptr;
        }
    }

private:
    T *m_ptr = nullptr;
};

class ComScope {
public:
    ComScope() : m_hr(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE)) {}
    ~ComScope() {
        if (SUCCEEDED(m_hr))
            CoUninitialize();
    }
    bool ok() const { return SUCCEEDED(m_hr) || m_hr == RPC_E_CHANGED_MODE; }

private:
    HRESULT m_hr;
};

HWND ownerWindow() {
    QWindow *window = QGuiApplication::focusWindow();
    if (!window) {
        const auto windows = QGuiApplication::topLevelWindows();
        if (!windows.isEmpty())
            window = windows.first();
    }
    return window ? reinterpret_cast<HWND>(window->winId()) : nullptr;
}

QString openFolder() {
    const QString videos = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
    return QDir(videos).exists() ? videos : QDir::homePath();
}

void setInitialFolder(IFileDialog *dialog, const QString &directory) {
    if (directory.isEmpty() || !QDir(directory).exists())
        return;
    const std::wstring wide = QDir::toNativeSeparators(directory).toStdWString();
    ComPtr<IShellItem> folder;
    if (SUCCEEDED(SHCreateItemFromParsingName(wide.c_str(), nullptr, IID_PPV_ARGS(folder.put()))))
        dialog->SetFolder(folder.get());
}

bool readResultPath(IFileDialog *dialog, QString *path) {
    ComPtr<IShellItem> item;
    if (FAILED(dialog->GetResult(item.put())) || !item)
        return false;
    PWSTR raw = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &raw)) || !raw)
        return false;
    *path = QString::fromWCharArray(raw);
    CoTaskMemFree(raw);
    return !path->isEmpty();
}

constexpr DWORD kQualityGroupId = 100;
constexpr DWORD kQualityComboId = 101;
}

WinFilePicker::WinFilePicker(QObject *parent) : FilePicker(parent) {}

void WinFilePicker::openVideo() {
    if (m_active)
        return;
    m_active = true;

    // Defer past the triggering QML click/key handler before entering a modal Win32 loop.
    QTimer::singleShot(0, this, [this] {
        const auto finish = [this] { m_active = false; };
        ComScope com;
        ComPtr<IFileOpenDialog> dialog;
        if (!com.ok()
            || FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                       IID_PPV_ARGS(dialog.put())))) {
            finish();
            emit failed(QStringLiteral("Could not open the Windows file dialog."));
            return;
        }

        const std::wstring title = tr("Open Video File").toStdWString();
        const std::wstring okLabel = tr("Open").toStdWString();
        const std::wstring videoLabel = tr("Video files").toStdWString();
        const std::wstring allLabel = tr("All files").toStdWString();
        const COMDLG_FILTERSPEC filters[] = {
            {videoLabel.c_str(), L"*.avi;*.m4v;*.mkv;*.mov;*.mp4;*.mpeg;*.mpg;*.webm"},
            {allLabel.c_str(), L"*.*"},
        };

        DWORD options = 0;
        if (SUCCEEDED(dialog->GetOptions(&options)))
            dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST);
        dialog->SetTitle(title.c_str());
        dialog->SetOkButtonLabel(okLabel.c_str());
        dialog->SetFileTypes(2, filters);
        dialog->SetFileTypeIndex(1);
        setInitialFolder(dialog.get(), openFolder());

        const HRESULT hr = dialog->Show(ownerWindow());
        if (hr == HRESULT_FROM_WIN32(ERROR_CANCELLED)) {
            finish();
            return;
        }
        QString selected;
        if (FAILED(hr) || !readResultPath(dialog.get(), &selected)) {
            finish();
            emit failed(QStringLiteral("Could not open the Windows file dialog."));
            return;
        }
        finish();
        emit openSelected(QUrl::fromLocalFile(selected));
    });
}

void WinFilePicker::exportVideo(const QUrl &suggestedUrl, const QList<int> &scaleHeights) {
    if (m_active)
        return;
    m_active = true;

    QTimer::singleShot(0, this, [this, suggestedUrl, scaleHeights] {
        const auto finish = [this] { m_active = false; };
        ComScope com;
        ComPtr<IFileSaveDialog> dialog;
        if (!com.ok()
            || FAILED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER,
                                       IID_PPV_ARGS(dialog.put())))) {
            finish();
            emit failed(QStringLiteral("Could not open the Windows save dialog."));
            return;
        }

        const QFileInfo target(suggestedUrl.toLocalFile());
        const bool isMkv = target.suffix().compare(QStringLiteral("mkv"), Qt::CaseInsensitive) == 0;
        const std::wstring title = tr("Save Video File").toStdWString();
        const std::wstring okLabel = tr("Export").toStdWString();
        const std::wstring filterLabel = isMkv
            ? std::wstring(L"MKV video")
            : tr("MP4 video").toStdWString();
        const std::wstring fileName = target.fileName().toStdWString();
        const COMDLG_FILTERSPEC filters[] = {
            {filterLabel.c_str(), isMkv ? L"*.mkv" : L"*.mp4"},
        };

        DWORD options = 0;
        if (SUCCEEDED(dialog->GetOptions(&options)))
            dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_OVERWRITEPROMPT | FOS_PATHMUSTEXIST);
        dialog->SetTitle(title.c_str());
        dialog->SetOkButtonLabel(okLabel.c_str());
        dialog->SetFileTypes(1, filters);
        dialog->SetFileTypeIndex(1);
        dialog->SetDefaultExtension(isMkv ? L"mkv" : L"mp4");
        setInitialFolder(dialog.get(), target.absolutePath());
        if (!fileName.empty())
            dialog->SetFileName(fileName.c_str());

        ComPtr<IFileDialogCustomize> customize;
        if (!scaleHeights.isEmpty()
            && SUCCEEDED(dialog->QueryInterface(IID_PPV_ARGS(customize.put())))) {
            const std::wstring groupLabel = tr("Quality").toStdWString();
            const std::wstring originalLabel = tr("Original").toStdWString();
            customize->StartVisualGroup(kQualityGroupId, groupLabel.c_str());
            customize->AddComboBox(kQualityComboId);
            customize->AddControlItem(kQualityComboId, 0, originalLabel.c_str());
            for (const int height : scaleHeights) {
                const std::wstring label = QStringLiteral("%1p").arg(height).toStdWString();
                customize->AddControlItem(kQualityComboId, static_cast<DWORD>(height), label.c_str());
            }
            customize->SetSelectedControlItem(kQualityComboId, 0);
            customize->EndVisualGroup();
        }

        const HRESULT hr = dialog->Show(ownerWindow());
        if (hr == HRESULT_FROM_WIN32(ERROR_CANCELLED)) {
            finish();
            return;
        }
        QString selected;
        if (FAILED(hr) || !readResultPath(dialog.get(), &selected)) {
            finish();
            emit failed(QStringLiteral("Could not open the Windows save dialog."));
            return;
        }

        int scaleHeight = 0;
        if (customize) {
            DWORD chosen = 0;
            if (SUCCEEDED(customize->GetSelectedControlItem(kQualityComboId, &chosen)))
                scaleHeight = static_cast<int>(chosen);
        }
        finish();
        emit exportSelected(QUrl::fromLocalFile(selected), scaleHeight);
    });
}
