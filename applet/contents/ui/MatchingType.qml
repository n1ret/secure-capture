import QtQuick.Layouts
import QtQuick.Controls as QQC2
import org.kde.kirigami as Kirigami

SquareButton {
    function getText() {
        switch (matchingType) {
            case MatchingType.DesktopFile: return i18n("Desktop file name");
            case MatchingType.ResourceClass: return i18n("Resource class");
            case MatchingType.Title: return i18n("Title");
        }
    }

    function getIcon(type) {
        switch (type) {
            case MatchingType.DesktopFile: return "application-x-desktop";
            case MatchingType.ResourceClass: return "filename-and-amarok";
            case MatchingType.Title: return "format-text-bold";
        }
    }

    function fromString(type) {
        switch (type) {
            case "desktopFile": return MatchingType.DesktopFile;
            case "resourceClass": return MatchingType.ResourceClass;
            case "title": return MatchingType.Title;
        }
    }

    enum Type {
        DesktopFile,
        ResourceClass,
        Title
    }
    property int typesCount: 3

    property int matchingType: MatchingType.DesktopFile

    readonly property string typeName: {
        switch (matchingType) {
            case MatchingType.DesktopFile: return "desktopFile";
            case MatchingType.ResourceClass: return "resourceClass";
            case MatchingType.Title: return "title";
        }
    }

    Layout.fillHeight: true

    contentItem: MediumIcon {
        source: getIcon(matchingType)
    }

    QQC2.ToolTip.text: getText()
    QQC2.ToolTip.visible: hovered

    onClicked: {
        matchingType = (matchingType + 1) % typesCount;
    }
}
