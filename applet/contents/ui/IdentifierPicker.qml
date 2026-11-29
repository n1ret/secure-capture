import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.plasma.workspace.dbus

SquareButton {
    id: picker

    Layout.fillHeight: true

    QtObject {
        id: internal
        property bool picking: false
    }

    // The item that receives the picked ID, e.g. a TextField. Anything with a `text` property works.
    property Item target
    // Set this from the parent, e.g. to root.kwinAvailable
    property bool available: true
    // The type of identifier being picked
    property int pickingType: MatchingType.DesktopFile
    // True while KWin is waiting for the user to click a window
    readonly property alias picking: internal.picking

    // Emitted with the ID after it has been written to `target`
    signal picked(string identifier)

    function pick() {
        if (internal.picking)
            return;
        internal.picking = true;

        const pending = SessionBus.asyncCall({
            "service": "org.kde.KWin",
            "path": "/KWin",
            "iface": "org.kde.KWin",
            "member": "queryWindowInfo",
            "arguments": []
        });

        pending.finished.connect(() => {
            internal.picking = false;
            // Esc cancels with an error reply, which is normal, so it is ignored
            if (!pending.isError) {
                const info = pending.value || {};
                let id = "";
                switch (pickingType) {
                    case MatchingType.DesktopFile:
                        id = info.desktopFile;
                        break;
                    case MatchingType.ResourceClass:
                        id = info.resourceClass;
                        break;
                    case MatchingType.Title:
                        id = info.caption;
                        break;
                }
                if (id) {
                    if (picker.target) {
                        picker.target.text = id;
                        picker.target.forceActiveFocus();
                    }
                    picker.picked(id);
                }
            }
            pending.destroy();
        });
    }

    icon.name: "color-picker"
    enabled: picker.available && !picking
    onClicked: pick()

    QQC2.ToolTip.text: picking ? i18n("Click a window… (Esc to cancel)") : i18n("Pick a window")
    QQC2.ToolTip.visible: hovered || picking
}
