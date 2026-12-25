import QtQuick

pragma Singleton

QtObject {
    readonly property color bgPrimary: "#0c0e14"
    readonly property color bgSecondary: "#141721"
    readonly property color bgCard: "#191d2a"
    readonly property color bgHover: "#222738"
    readonly property color bgActive: "#2a3045"

    readonly property color borderSubtle: "#23283a"
    readonly property color borderMedium: "#323950"
    readonly property color borderFocus: "#38bdf8"

    readonly property color accent: "#38bdf8"
    readonly property color accentHover: "#0284c7"
    readonly property color accentTelegram: "#229ed9"
    readonly property color accentSuccess: "#10b981"
    readonly property color accentWarning: "#f59e0b"
    readonly property color accentDanger: "#f43f5e"
    readonly property color accentPurple: "#818cf8"

    readonly property color textPrimary: "#f8fafc"
    readonly property color textSecondary: "#94a3b8"
    readonly property color textMuted: "#64748b"

    readonly property int radiusSm: 6
    readonly property int radiusMd: 10
    readonly property int radiusLg: 14
    readonly property int radiusXl: 20

    readonly property font fontTitle: Qt.font({ family: "Inter, Cantarell, Sans-Serif", pixelSize: 18, bold: true })
    readonly property font fontHeading: Qt.font({ family: "Inter, Cantarell, Sans-Serif", pixelSize: 15, bold: true })
    readonly property font fontBody: Qt.font({ family: "Inter, Cantarell, Sans-Serif", pixelSize: 13, bold: false })
    readonly property font fontBodyBold: Qt.font({ family: "Inter, Cantarell, Sans-Serif", pixelSize: 13, bold: true })
    readonly property font fontSmall: Qt.font({ family: "Inter, Cantarell, Sans-Serif", pixelSize: 11, bold: false })
    readonly property font fontSmallBold: Qt.font({ family: "Inter, Cantarell, Sans-Serif", pixelSize: 11, bold: true })
    readonly property font fontCode: Qt.font({ family: "JetBrains Mono, Fira Code, monospace", pixelSize: 12, bold: false })
}
