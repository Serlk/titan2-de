#include "inputguard.h"
#include <QCoreApplication>
#include <QGuiApplication>
#include <QInputMethodQueryEvent>
#include <QLoggingCategory>
#include <QTimer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QWindow>
#include <QtWaylandClient/private/qwaylanddisplay_p.h>
#include <QtWaylandClient/private/qwaylandinputdevice_p.h>
#include <QtWaylandClient/private/qwaylandintegration_p.h>
#include <QtWaylandClient/private/qwaylandtextinputinterface_p.h>
#include <QtWaylandClient/private/qwaylandwindow_p.h>
#include <QtWaylandClient/private/qwaylandtextinputv3_p.h>
#include <QtWaylandClient/private/wayland-text-input-unstable-v3-client-protocol.h>
#include <QLibraryInfo>

Q_LOGGING_CATEGORY(lcInputGuard, "fieldsignal.focus.input", QtInfoMsg)

namespace {
bool acceptsInput(QObject *object) {
  if (!object) return false;
  QInputMethodQueryEvent query(Qt::ImEnabled);
  QCoreApplication::sendEvent(object, &query);
  return query.value(Qt::ImEnabled).toBool();
}

void syncTextInput() {
  using namespace QtWaylandClient;
  auto *integration = QWaylandIntegration::instance();
  auto *device = integration && integration->display() ? integration->display()->defaultInputDevice() : nullptr;
  auto *input = device ? device->textInput() : nullptr;
  // the window of the focused item: focusWindow() may name another of our windows (the
  // shade, the overlay), whose surface text-input never entered — a request for it is ignored
  QObject *focus = QGuiApplication::focusObject();
  QWindow *window = nullptr;
  if (auto *item = qobject_cast<QQuickItem *>(focus)) window = item->window();
  else if (auto *w = qobject_cast<QWindow *>(focus)) window = w;
  if (!window) window = QGuiApplication::focusWindow();
  if (!input || !window || !window->handle()) return;
  auto *surface = static_cast<QWaylandWindow *>(window->handle())->wlSurface();
  if (!surface) return;
  const bool accepts = acceptsInput(focus);
  qCDebug(lcInputGuard) << "text input" << (accepts ? "on" : "off") << "for" << focus << "in" << window->objectName()
                        << "focus window" << (QGuiApplication::focusWindow() ? QGuiApplication::focusWindow()->objectName() : QString());
  if (QLibraryInfo::version() >= QVersionNumber(6, 12)) {
    // Qt 6.12 tracks enabled surfaces itself; it just never gets asked within one window
    if (accepts) {
      input->enableSurface(surface);
      input->updateState(Qt::ImQueryAll, QWaylandTextInputInterface::update_state_enter);
    } else
      input->disableSurface(surface);
    return;
  }
  // Qt 6.11: enableSurface/disableSurface are empty stubs, text-input-v3 is enabled on enter
  // and disabled on leave only. Send the requests ourselves (commit through Qt: it counts the
  // serials the compositor's done events refer to).
  if (!integration->display()->textInputManagerv3()) return;   // another protocol: Qt's business
  auto *v3 = static_cast<QWaylandTextInputv3 *>(input);
  if (!v3->object()) return;
  if (accepts) {
    zwp_text_input_v3_enable(v3->object());
    input->updateState(Qt::ImQueryAll, QWaylandTextInputInterface::update_state_enter);
  } else
    zwp_text_input_v3_disable(v3->object());
  input->commit();
}
}

void installInputGuard() {
  if (!QGuiApplication::platformName().startsWith("wayland")) return;
  // after Qt's own input context has handled the change (it may have just enabled the window)
  auto later = [] { QTimer::singleShot(0, qGuiApp, [] { syncTextInput(); }); };
  QObject::connect(qGuiApp, &QGuiApplication::focusObjectChanged, qGuiApp, later);
  // a window that gets the keyboard back is entered (and, on 6.11, enabled) a moment later
  QObject::connect(qGuiApp, &QGuiApplication::focusWindowChanged, qGuiApp, [later] {
    later();
    QTimer::singleShot(250, qGuiApp, [] { syncTextInput(); });
  });
}
