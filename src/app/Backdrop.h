#pragma once

// Before QQuickWindow::create(): see-through where the window's background is
// (Theme.qml), for the Mica behind it. And it stays so: the window's color
// turns opaque while it is inactive, QQuickWindow::setColor() then takes the
// alpha out of the format, though the swap chain made with it keeps its
// alpha, and Qt's D3D11 backend logged a warning about that on every resize
// after. Without Mica too (Windows 10) wherever Direct3D draws: a swap chain
// without alpha is not scaled, and the frame in which its size and the
// window's differ (every time the window grows or shrinks) had the difference
// filled black: the box typed open in a folder flashed black under its rows
// (GitHub #234). With alpha it is a composition swap chain, stretched for
// that frame. The software renderer has none.

#include "SystemTheme.h"

#include <QObject>
#include <QQuickWindow>
#include <QSurfaceFormat>

namespace ws {

inline void prepareBackdrop(QQuickWindow* window)
{
    if (!SystemTheme::backdropAvailable() && QQuickWindow::graphicsApi() != QSGRendererInterface::Direct3D11)
        return;
    const auto keepAlpha = [window] {
        QSurfaceFormat format = window->requestedFormat();
        if (format.alphaBufferSize() < 8) {
            format.setAlphaBufferSize(8);
            window->setFormat(format);
        }
    };
    keepAlpha();
    QObject::connect(window, &QQuickWindow::colorChanged, window, keepAlpha);
}

} // namespace ws
