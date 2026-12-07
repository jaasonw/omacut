#pragma once

#include "filepicker.h"

// macOS has no XDG portal, so the native open and save panels stand in for it.
class MacFilePicker : public FilePicker {
public:
    using FilePicker::FilePicker;

    void openVideo() override;
    void exportVideo(const QUrl &suggestedUrl, const QList<int> &scaleHeights) override;
};
