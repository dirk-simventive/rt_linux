// Run with QT_QPA_PLATFORM=offscreen using the same Qt backend as Live.
#include <opencv2/highgui.hpp>
#include <QApplication>
#include <QGraphicsView>
#include <QTimer>
#include <QShortcut>
#include <QTest>
#include <cassert>
#include "record_key.hpp"

int main() {
    for (auto title : {"CS20 single", "CS20 dual"}) {
        cv::namedWindow(title, cv::WINDOW_NORMAL | cv::WINDOW_KEEPRATIO | cv::WINDOW_GUI_NORMAL);
        RecordKey record;
        record.install();
        cv::imshow(title, cv::Mat::zeros(370, 320, CV_8U));
        cv::waitKeyEx(30);
        auto* window = QApplication::activeWindow();
        assert(window);
        // A competing window shortcut used to intercept Space before KeyPress.
        new QShortcut(QKeySequence(Qt::Key_Space), window);
        auto* view = window->findChild<QGraphicsView*>();
        assert(view);
        for (QWidget* target : {window, static_cast<QWidget*>(view)}) {
            target->setFocus();
            assert(QApplication::focusWidget() == target);
            QTest::keyClick(target, Qt::Key_Space);
            assert(record.take(cv::waitKeyEx(5)));
            auto press = [&](Qt::Key key, bool repeat = false) {
                QTimer::singleShot(1, [=] {
                    QCoreApplication::postEvent(target, new QKeyEvent(QEvent::KeyPress,
                        key, Qt::NoModifier, 0, key == Qt::Key_Right ? 0xff53 : 32,
                        0, key == Qt::Key_Right ? "" : " ", repeat));
                });
                return record.take(cv::waitKeyEx(30));
            };
            for (auto key : {Qt::Key_Right, Qt::Key_Space}) {
                assert(press(key));
                assert(!record.take(-1));
                assert(!press(key, true));
            }
            assert(record.take(' '));
            assert(record.take(0xff53));
            assert(!record.take('e'));
        }
        cv::destroyWindow(title);
    }
}
