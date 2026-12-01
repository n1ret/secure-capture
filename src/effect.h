#pragma once

#include <optional>

#include <kwin/effect/effect.h>

#include <QDBusContext>
#include <QHash>
#include <QStringList>
#include <qcontainerfwd.h>
#include <qobject.h>

namespace KWin {
namespace SecureCapture {
enum class MatchingType { DesktopFile, ResourceClass, Title };

struct AllowlistEntry {
    SecureCapture::MatchingType type;
    QString pattern;

    bool operator==(const AllowlistEntry &other) const {
      return type == other.type && pattern == other.pattern;
    }
  };

  struct TriggerEntry {
    SecureCapture::MatchingType type;
    bool enable;
    QString pattern;

    bool operator==(const TriggerEntry &other) const {
      return type == other.type && enable == other.enable &&
             pattern == other.pattern;
    }
  };
}

class Window;

class SecureCaptureEffect final : public Effect, protected QDBusContext {
  Q_OBJECT
  Q_CLASSINFO("D-Bus Interface", "org.kde.SecureCapture")
  Q_PROPERTY(bool active READ active)
  Q_PROPERTY(bool manualEnabled READ manualEnabled)
  Q_PROPERTY(bool manualDisabled READ manualDisabled)
  Q_PROPERTY(bool protectDesktop READ protectDesktop)
  Q_PROPERTY(bool protectPanels READ protectPanels)
  Q_PROPERTY(bool protectTabSwitcher READ protectTabSwitcher)
  Q_PROPERTY(bool backendAvailable READ backendAvailable)
  Q_PROPERTY(QStringList allowlist READ allowlist)
  Q_PROPERTY(QStringList triggers READ triggers)

public:
  explicit SecureCaptureEffect();
  ~SecureCaptureEffect() override;

  bool active() const;
  bool manualEnabled() const;
  bool manualDisabled() const;
  bool protectDesktop() const;
  bool protectPanels() const;
  bool protectTabSwitcher() const;
  bool backendAvailable() const;
  QStringList allowlist() const;
  QStringList triggers() const;

public Q_SLOTS:
  Q_SCRIPTABLE void setEnabled(bool enabled);
  Q_SCRIPTABLE void setDisabled(bool disabled);
  Q_SCRIPTABLE void setProtectDesktop(bool protect);
  Q_SCRIPTABLE void setProtectPanels(bool protect);
  Q_SCRIPTABLE void setProtectTabSwitcher(bool protect);
  Q_SCRIPTABLE void setAllowlist(const QStringList &patterns);
  Q_SCRIPTABLE void setTriggers(const QStringList &rules);

private:
  void loadConfiguration();
  void saveConfiguration();
  void updateState(EffectWindow *excludeWindow = nullptr);
  void applyToAllWindows();
  void applyToWindow(EffectWindow *window);
  void restoreModifiedWindows();
  void windowAdded(EffectWindow *window);
  void windowClosed(EffectWindow *window);
  bool isApplicationWindow(Window *window) const;
  bool isWindowProtectable(Window *window) const;
  bool isTabSwitcher(Window *window) const;
  void updateCaptureWindowSelection();
  bool isAllowlisted(Window *window) const;
  std::optional<bool>
  hasActiveTrigger(EffectWindow *excludeWindow = nullptr) const;

  void emitPropertiesChanged(const QVariantMap &changed);

  bool _manualEnabled = false;
  bool _manualDisabled = false;
  bool _active = false;
  bool _protectDesktop = false;
  bool _protectPanels = false;
  bool _protectTabSwitcher = false;
  bool _backendAvailable = false;
  QList<SecureCapture::AllowlistEntry> _allowlist;
  QList<SecureCapture::TriggerEntry> _triggers;
  QHash<Window *, bool> _preActiveCaptureState;
};
} // namespace KWin
