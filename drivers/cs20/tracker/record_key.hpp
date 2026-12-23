#pragma once
#include <QCoreApplication>
#include <QKeyEvent>
#include <utility>

// OpenCV's Qt image viewport handles arrows as scrolling when it has focus.
// Capture both recording keys before the viewport handles them. Live has one window per process.
class RecordKey final : public QObject {
    bool pending = false;

    bool eventFilter(QObject*, QEvent* event) override {
        if (event->type() != QEvent::ShortcutOverride && event->type() != QEvent::KeyPress)
            return false;
        auto* key = static_cast<QKeyEvent*>(event);
        if (key->key() != Qt::Key_Right && key->key() != Qt::Key_Space) return false;
        // Claim the shortcut before Qt dispatches it to another action.
        // Only the subsequent KeyPress should trigger a take.
        if (event->type() == QEvent::ShortcutOverride) {
            key->accept();
            return true;
        }
        if (!key->isAutoRepeat()) pending = true;
        return true;
    }

public:
    void install() {
        if (auto* app = QCoreApplication::instance()) app->installEventFilter(this);
    }

    bool take(int key) {
        constexpr int x11Right = 0xff53;
        return std::exchange(pending, false) || key == Qt::Key_Right || key == x11Right || key == ' ';
    }
};
