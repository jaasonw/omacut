#pragma once

#include "filepicker.h"

class WinFilePicker : public FilePicker {
    Q_OBJECT

public:
    explicit WinFilePicker(QObject *parent = nullptr);

    void openVideo() override;
    void exportVideo(const QUrl &suggestedUrl, const QList<int> &scaleHeights) override;

private:
    bool m_active = false;
};
