#include "effect.h"

#include <kwin/effect/effecthandler.h>
#include <kwin/effect/effectwindow.h>
#include <kwin/window.h>

#include <KConfigGroup>
#include <KSharedConfig>

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDebug>
#include <QMetaProperty>
#include <QRegularExpression>
#include <qchar.h>
#include <qcontainerfwd.h>
#include <qhashfunctions.h>
#include <qlist.h>
#include <qlogging.h>
#include <qobject.h>
#include <qvariant.h>
#include <tuple>

namespace {
using MatchingType = KWin::SecureCapture::MatchingType;
using TriggerEntry = KWin::SecureCapture::TriggerEntry;
using AllowlistEntry = KWin::SecureCapture::AllowlistEntry;

const auto serviceName = QStringLiteral("org.kde.SecureCapture");
const auto objectPath = QStringLiteral("/SecureCapture");
const auto configGroup = QStringLiteral("SecureCapture");

bool validPattern(const QString &pattern) {
  return !pattern.isEmpty() && !pattern.contains(QLatin1Char('\n')) &&
         !pattern.contains(QLatin1Char('\r'));
}

QString matchingTypeToString(MatchingType type) {
  switch (type) {
  case MatchingType::DesktopFile:
    return QStringLiteral("desktopFile");
  case MatchingType::ResourceClass:
    return QStringLiteral("resourceClass");
  case MatchingType::Title:
    return QStringLiteral("title");
  }
}

std::optional<MatchingType> stringToMatchingType(const QString &str) {
  if (str == QLatin1String("desktopFile")) {
    return MatchingType::DesktopFile;
  } else if (str == QLatin1String("resourceClass")) {
    return MatchingType::ResourceClass;
  } else if (str == QLatin1String("title")) {
    return MatchingType::Title;
  }

  return std::nullopt;
}

QString applicationIdentifier(KWin::Window *window, MatchingType type) {
  switch (type) {
  case MatchingType::DesktopFile:
    return window->desktopFileName();
  case MatchingType::ResourceClass:
    return window->resourceClass();
  case MatchingType::Title:
    return window->caption();
  }
}

bool matchesPattern(const QString &value, const QString &pattern) {
  QString expression;
  const QStringList parts = pattern.split(QLatin1Char('*'));
  for (qsizetype i = 0; i < parts.size(); ++i) {
    if (i > 0) {
      expression += QStringLiteral(".*");
    }
    expression += QRegularExpression::escape(parts.at(i));
  }
  return QRegularExpression(QStringLiteral("\\A") + expression +
                            QStringLiteral("\\z"))
      .match(value)
      .hasMatch();
}

std::variant<QList<AllowlistEntry>, std::tuple<QString, QString>>
parseAllowlist(const QStringList &allowlist) {
  QList<AllowlistEntry> parsed;
  for (const auto &entry : allowlist) {
    auto splitted = entry.split(QChar::fromLatin1('\t'));

    auto typeStr = splitted.value(0);
    auto type = stringToMatchingType(typeStr);
    if (!type.has_value()) {
      return std::make_tuple(
          QStringLiteral("InvalidMatchingType"),
          QStringLiteral("Invalid allowlist entry type: %1").arg(typeStr));
    }

    AllowlistEntry allowlistEntry{type.value(), splitted.value(1)};

    if (validPattern(allowlistEntry.pattern) &&
        !parsed.contains(allowlistEntry)) {
      parsed.append(allowlistEntry);
    }
  }

  return parsed;
}

std::variant<QList<TriggerEntry>, std::tuple<QString, QString>>
parseTriggers(const QStringList &triggers) {
  QList<TriggerEntry> parsed;
  for (const auto &entry : triggers) {
    auto splitted = entry.split(QChar::fromLatin1('\t'));

    auto typeStr = splitted.value(0);
    auto type = stringToMatchingType(typeStr);
    if (!type.has_value()) {
      return std::make_tuple(
          QStringLiteral("InvalidMatchingType"),
          QStringLiteral("Invalid trigger entry type: %1").arg(typeStr));
    }

    TriggerEntry triggerEntry{type.value(),
                              splitted.value(1) == QStringLiteral("1"),
                              splitted.value(2)};

    if (validPattern(triggerEntry.pattern) && !parsed.contains(triggerEntry)) {
      parsed.append(triggerEntry);
    }
  }

  return parsed;
}

#ifndef QT_NO_DEBUG
inline void dumpProperties(const QObject *obj, const char *reason) {
  qDebug() << reason;

  const QMetaObject *mo = obj->metaObject();
  qDebug().nospace() << "=== " << mo->className() << " @ " << obj << " ===";

  for (int i = 0; i < mo->propertyCount(); ++i) {
    const QMetaProperty p = mo->property(i);
    qDebug().nospace() << "  " << p.name() << " = " << p.read(obj);
  }
  for (const QByteArray &name : obj->dynamicPropertyNames()) {
    qDebug().nospace() << "  [dyn] " << name << " = "
                       << obj->property(name.constData());
  }
}
#define DUMP_PROPS(obj, reason) dumpProperties(obj, reason)
#else
#define DUMP_PROPS(obj, reason)                                                \
  do {                                                                         \
  } while (0)
#endif
} // namespace

namespace KWin {
SecureCaptureEffect::SecureCaptureEffect() {
  connect(effects, &EffectsHandler::windowAdded, this,
          &SecureCaptureEffect::windowAdded);
  connect(effects, &EffectsHandler::windowClosed, this,
          &SecureCaptureEffect::windowClosed);

  loadConfiguration();

  QDBusConnection bus = QDBusConnection::sessionBus();
  _backendAvailable = bus.registerService(serviceName);
  if (_backendAvailable) {
    const bool objectRegistered =
        bus.registerObject(objectPath, this,
                           QDBusConnection::ExportScriptableSlots |
                               QDBusConnection::ExportAllProperties);
    if (!objectRegistered) {
      bus.unregisterService(serviceName);
      _backendAvailable = false;
    }
  }

  updateState();

  emitPropertiesChanged(
      {{QStringLiteral("backendAvailable"), _backendAvailable}});
}

SecureCaptureEffect::~SecureCaptureEffect() {
  restoreModifiedWindows();
  QDBusConnection bus = QDBusConnection::sessionBus();
  if (_backendAvailable) {
    bus.unregisterObject(objectPath);
    bus.unregisterService(serviceName);
    emitPropertiesChanged({{QStringLiteral("backendAvailable"), false}});
  }
}

bool SecureCaptureEffect::active() const { return _active; }

bool SecureCaptureEffect::manualEnabled() const { return _manualEnabled; }

bool SecureCaptureEffect::manualDisabled() const { return _manualDisabled; }

bool SecureCaptureEffect::protectDesktop() const { return _protectDesktop; }

bool SecureCaptureEffect::protectPanels() const { return _protectPanels; }

bool SecureCaptureEffect::protectTabSwitcher() const {
  return _protectTabSwitcher;
}

bool SecureCaptureEffect::backendAvailable() const { return _backendAvailable; }

QStringList SecureCaptureEffect::allowlist() const {
  QStringList result;
  for (const AllowlistEntry &entry : _allowlist) {
    result.append(QStringLiteral("%1\t%2")
                      .arg(matchingTypeToString(entry.type))
                      .arg(entry.pattern));
  }
  return result;
}

QStringList SecureCaptureEffect::triggers() const {
  QStringList result;
  for (const TriggerEntry &trigger : _triggers) {
    result.append(QStringLiteral("%1\t%2\t%3")
                      .arg(matchingTypeToString(trigger.type))
                      .arg(trigger.enable)
                      .arg(trigger.pattern));
  }
  return result;
}

void SecureCaptureEffect::setEnabled(bool enabled) {
  if (_manualEnabled == enabled) {
    return;
  }
  _manualEnabled = enabled;
  saveConfiguration();
  updateState();

  emitPropertiesChanged({{QStringLiteral("manualEnabled"), _manualEnabled}});
}

void SecureCaptureEffect::setDisabled(bool disabled) {
  if (_manualDisabled == disabled) {
    return;
  }
  _manualDisabled = disabled;
  updateState();

  emitPropertiesChanged({{QStringLiteral("manualDisabled"), _manualDisabled}});
}

void SecureCaptureEffect::setProtectDesktop(bool protect) {
  if (_protectDesktop == protect) {
    return;
  }
  _protectDesktop = protect;
  saveConfiguration();
  updateCaptureWindowSelection();

  emitPropertiesChanged({{QStringLiteral("protectDesktop"), _protectDesktop}});
}

void SecureCaptureEffect::setProtectPanels(bool protect) {
  if (_protectPanels == protect) {
    return;
  }
  _protectPanels = protect;
  saveConfiguration();
  updateCaptureWindowSelection();

  emitPropertiesChanged({{QStringLiteral("protectPanels"), _protectPanels}});
}

void SecureCaptureEffect::setProtectTabSwitcher(bool protect) {
  if (_protectTabSwitcher == protect) {
    return;
  }
  _protectTabSwitcher = protect;
  saveConfiguration();
  updateCaptureWindowSelection();

  emitPropertiesChanged(
      {{QStringLiteral("protectTabSwitcher"), _protectTabSwitcher}});
}

void SecureCaptureEffect::setAllowlist(const QStringList &allowlist) {
  auto result = parseAllowlist(allowlist);
  QList<AllowlistEntry> parsed;
  if (std::holds_alternative<decltype(parsed)>(result)) {
    parsed = std::get<decltype(parsed)>(result);
  } else {
    auto error = std::get<std::tuple<QString, QString>>(result);
    sendErrorReply(std::get<0>(error), std::get<1>(error));
    return;
  }
  if (_allowlist == parsed) {
    return;
  }
  _allowlist = parsed;

  saveConfiguration();
  if (_active) {
    updateCaptureWindowSelection();
  }

  emitPropertiesChanged(
      {{QStringLiteral("allowlist"), SecureCaptureEffect::allowlist()}});
}

void SecureCaptureEffect::setTriggers(const QStringList &triggers) {
  auto result = parseTriggers(triggers);
  QList<TriggerEntry> parsed;
  if (std::holds_alternative<decltype(parsed)>(result)) {
    parsed = std::get<decltype(parsed)>(result);
  } else {
    auto error = std::get<std::tuple<QString, QString>>(result);
    sendErrorReply(std::get<0>(error), std::get<1>(error));
    return;
  }
  if (_triggers == parsed) {
    return;
  }
  _triggers = parsed;

  saveConfiguration();
  updateState();

  emitPropertiesChanged(
      {{QStringLiteral("triggers"), SecureCaptureEffect::triggers()}});
}

void SecureCaptureEffect::loadConfiguration() {
  const KConfigGroup group(KSharedConfig::openConfig(), configGroup);
  _manualEnabled = group.readEntry("ManualEnabled", false);
  const bool protectEssentialWindows =
      group.readEntry("ProtectEssentialWindows", false);
  _protectDesktop = group.hasKey("ProtectDesktop")
                        ? group.readEntry("ProtectDesktop", false)
                        : protectEssentialWindows;
  _protectPanels = group.hasKey("ProtectPanels")
                       ? group.readEntry("ProtectPanels", false)
                       : protectEssentialWindows;
  _protectTabSwitcher = group.readEntry("ProtectTabSwitcher", false);

  auto allowlistVariant = parseAllowlist(group.readEntry("Allowlist", QStringList{}));
  if (std::holds_alternative<QList<AllowlistEntry>>(allowlistVariant)) {
    _allowlist = std::get<QList<AllowlistEntry>>(allowlistVariant);
  } else {
    auto error = std::get<std::tuple<QString, QString>>(allowlistVariant);
    qWarning() << "Failed to load allowlist:" << std::get<1>(error);
  }
  auto triggersVariant = parseTriggers(group.readEntry("Triggers", QStringList{}));
  if (std::holds_alternative<QList<TriggerEntry>>(triggersVariant)) {
    _triggers = std::get<QList<TriggerEntry>>(triggersVariant);
  } else {
    auto error = std::get<std::tuple<QString, QString>>(triggersVariant);
    qWarning() << "Failed to load triggers:" << std::get<1>(error);
  }
}

void SecureCaptureEffect::saveConfiguration() {
  KConfigGroup group(KSharedConfig::openConfig(), configGroup);
  group.writeEntry("ManualEnabled", _manualEnabled);
  group.writeEntry("ProtectDesktop", _protectDesktop);
  group.writeEntry("ProtectPanels", _protectPanels);
  group.writeEntry("ProtectTabSwitcher", _protectTabSwitcher);
  group.writeEntry("Allowlist", allowlist());
  group.writeEntry("Triggers", triggers());
  group.sync();
}

std::optional<bool>
SecureCaptureEffect::hasActiveTrigger(EffectWindow *excludeWindow) const {
  std::optional<bool> triggerState;

  for (EffectWindow *effectWindow : effects->stackingOrder()) {
    if (effectWindow == excludeWindow) {
      continue;
    }

    Window *window = effectWindow->window();
    if (!isApplicationWindow(window)) {
      continue;
    }
    for (const auto &trigger : _triggers) {
      const QString identifier = applicationIdentifier(window, trigger.type);

      if (matchesPattern(identifier, trigger.pattern)) {
        if (!triggerState.has_value()) {
          triggerState = trigger.enable;
        }
        if (trigger.enable == false) {
          return false;
        }
      }
    }
  }

  return triggerState;
}

void SecureCaptureEffect::updateState(EffectWindow *excludeWindow) {
  const bool oldActive = _active;
  if (_manualDisabled) {
    _active = false;
  } else {
    auto triggerState = hasActiveTrigger(excludeWindow);
    if (triggerState.has_value()) {
      _active = triggerState.value();
    } else {
      _active = _manualEnabled;
    }
  }

  if (oldActive != _active) {
    if (_active) {
      applyToAllWindows();
    } else {
      restoreModifiedWindows();
    }

    emitPropertiesChanged({{QStringLiteral("active"), _active}});
  }
}

bool SecureCaptureEffect::isApplicationWindow(Window *window) const {
  if (window == nullptr || window->isDesktop() || window->isDock() ||
      window->isLockScreen() || window->isInputMethod() ||
      window->isOutline() || isTabSwitcher(window)) {
    return false;
  }
  return window->isNormalWindow() || window->isDialog() ||
         window->isUtility() || window->isSplash();
}

bool SecureCaptureEffect::isWindowProtectable(Window *window) const {
  if (isApplicationWindow(window)) {
    return true;
  }
  if (window == nullptr) {
    return false;
  }
  return (_protectDesktop && window->isDesktop()) ||
         (_protectPanels && (window->isDock() || window->isAppletPopup() ||
                             window->isTooltip())) ||
         (_protectTabSwitcher && isTabSwitcher(window)) ||
         window->caption() == QStringLiteral("Clipboard Popup");
}

bool SecureCaptureEffect::isTabSwitcher(Window *window) const {
  return window && window->isNormalWindow() && window->skipSwitcher() &&
         window->layer() == OverlayLayer &&
         window->desktopFileName().isEmpty() &&
         window->resourceName().isEmpty() && window->pid() <= 0;
}

void SecureCaptureEffect::updateCaptureWindowSelection() {
  for (auto it = _preActiveCaptureState.begin();
       it != _preActiveCaptureState.end();) {
    if (!isWindowProtectable(it.key())) {
      if (it.key() != nullptr) {
        it.key()->setExcludeFromCapture(it.value());
      }
      it = _preActiveCaptureState.erase(it);
    } else {
      ++it;
    }
  }
  if (_active) {
    applyToAllWindows();
  }
}

bool SecureCaptureEffect::isAllowlisted(Window *window) const {
  for (const auto &entry : _allowlist) {
    const QString identifier = applicationIdentifier(window, entry.type);

    if (matchesPattern(identifier, entry.pattern)) {
      return true;
    }
  }
  return false;
}

void SecureCaptureEffect::applyToWindow(EffectWindow *effectWindow) {
  if (!_active) {
    return;
  }
  Window *window = effectWindow != nullptr ? effectWindow->window() : nullptr;
  if (!isWindowProtectable(window)) {
    return;
  }

  if (!_preActiveCaptureState.contains(window)) {
    _preActiveCaptureState.insert(window, window->excludeFromCapture());
  }
  window->setExcludeFromCapture(_active && !isAllowlisted(window));
}

void SecureCaptureEffect::applyToAllWindows() {
  for (EffectWindow *window : effects->stackingOrder()) {
    applyToWindow(window);
  }
}

void SecureCaptureEffect::restoreModifiedWindows() {
  for (auto it = _preActiveCaptureState.cbegin();
       it != _preActiveCaptureState.cend(); ++it) {
    if (it.key()) {
      it.key()->setExcludeFromCapture(it.value());
    }
  }
  _preActiveCaptureState.clear();
}

void SecureCaptureEffect::windowAdded(EffectWindow *window) {
  DUMP_PROPS(window->window(), "Window added: ");

  applyToWindow(window);
  updateState();
}

void SecureCaptureEffect::windowClosed(EffectWindow *effectWindow) {
  if (effectWindow) {
    _preActiveCaptureState.remove(effectWindow->window());
  }
  updateState(effectWindow);
}

void SecureCaptureEffect::emitPropertiesChanged(const QVariantMap &changed) {
  if (changed.isEmpty())
    return;

  QDBusMessage message = QDBusMessage::createSignal(
      objectPath, QStringLiteral("org.freedesktop.DBus.Properties"),
      QStringLiteral("PropertiesChanged"));

  message << QStringLiteral("org.kde.SecureCapture") << changed
          << QStringList{};

  if (!QDBusConnection::sessionBus().send(message)) {
    qWarning() << "Failed to emit PropertiesChanged:"
               << QDBusConnection::sessionBus().lastError().message();
  }
}

KWIN_EFFECT_FACTORY(SecureCaptureEffect, "metadata.json")
} // namespace KWin

#include "effect.moc"
