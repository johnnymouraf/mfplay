import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import MFPlay

// The home screen: the consoles on the network and the saved ones.
FocusScope {
    id: page

    required property ConsolesController consoles
    required property SettingsController settings
    // The page's side margins, set by the shell.
    property int sideMargin: Theme.space6
    // Room the footer keeps free under the list.
    property int bottomInset: 0
    property int currentIndex: 0

    readonly property bool hasConsoles: page.consoles.model.count > 0
    readonly property bool listMode: page.settings.consoleView === "list"
    // The width the counters and the cards share; both use the same columns.
    readonly property real gridWidth: Math.max(0, scroller.width - 2 * page.ringRoom)
    // Enough for a card's name, address and action at the minimum window.
    readonly property int minimumColumnWidth: 216
    readonly property int columnCount: {
        const minimum = page.minimumColumnWidth + Theme.space4;

        return Math.max(2, Math.min(4, Math.floor((page.gridWidth + Theme.space4) / minimum)));
    }
    // The design narrows the gaps along with the column count.
    readonly property int cardGap: page.columnCount >= 4 ? Theme.space4 : Theme.space3
    readonly property real columnWidth: Math.max(0,
                                                  (page.gridWidth
                                                   - page.cardGap * (page.columnCount - 1))
                                                  / page.columnCount)
    // The grid's card: the badge row over the body; the list's row: the
    // action and its padding.
    readonly property int cardHeight: page.listMode
                                      ? Theme.sizeControlLg + 2 * Theme.space4
                                      : 182
    // Room around the cards for the focus ring, which the scroller would clip.
    readonly property int ringRoom: Theme.sizeFocusRing + 1
    readonly property int topMargin: 26
    readonly property int emptyTopMargin: Theme.space10

    signal toastRequested(string tone, string title, string message)

    function focusFirstControl() {
        if (page.hasConsoles) {
            cardsArea.forceActiveFocus(Qt.TabFocusReason);
            return;
        }

        emptyState.focusAction();
    }

    function focusCard(key) {
        for (let i = 0; i < cards.count; ++i) {
            if (cards.itemAt(i).key === key) {
                page.currentIndex = i;
                cardsArea.forceActiveFocus(Qt.TabFocusReason);
                page.revealItem(cards.itemAt(i));
                return;
            }
        }
    }

    // The add tile follows the cards, so it is the last index.
    function navigableItem(index) {
        if (index === cards.count) {
            return addTile;
        }

        return cards.itemAt(index);
    }

    function moveCurrent(step) {
        const next = page.currentIndex + step;

        if (next < 0 || next > cards.count) {
            return;
        }

        page.currentIndex = next;
        page.revealItem(page.navigableItem(next));
    }

    function revealItem(item) {
        if (!item) {
            return;
        }

        const itemTop = item.mapToItem(content, 0, 0).y + content.y;
        const top = itemTop - page.ringRoom;
        const bottom = itemTop + item.height + page.ringRoom;

        if (top < scroller.contentY) {
            scroller.contentY = top;
            return;
        }

        if (bottom > scroller.contentY + scroller.height) {
            scroller.contentY = bottom - scroller.height;
        }
    }

    function triggerCurrent() {
        if (page.currentIndex === cards.count) {
            addDialog.openEmpty();
            return;
        }

        cards.itemAt(page.currentIndex)?.triggerPrimary();
    }

    function openCurrentMenu() {
        if (page.currentIndex === cards.count) {
            return;
        }

        cards.itemAt(page.currentIndex)?.openMenu();
    }

    function handleCardKey(event) {
        switch (event.key) {
        case Qt.Key_Left:
            page.moveCurrent(-1);
            break;
        case Qt.Key_Right:
            page.moveCurrent(1);
            break;
        case Qt.Key_Up:
            page.moveCurrent(-grid.columns);
            break;
        case Qt.Key_Down:
            page.moveCurrent(grid.columns);
            break;
        case Qt.Key_Return:
        case Qt.Key_Enter:
        case Qt.Key_Space:
            page.triggerCurrent();
            break;
        case Qt.Key_Menu:
            page.openCurrentMenu();
            break;
        default:
            return;
        }

        event.accepted = true;
    }

    onHasConsolesChanged: {
        if (page.activeFocus) {
            page.focusFirstControl();
        }
    }

    Connections {
        target: page.consoles.model

        function onCountChanged() {
            page.currentIndex = Math.min(page.currentIndex, page.consoles.model.count);
        }
    }

    ColumnLayout {
        id: emptyView

        anchors.fill: parent
        anchors.topMargin: page.emptyTopMargin
        anchors.leftMargin: page.sideMargin
        anchors.rightMargin: page.sideMargin
        anchors.bottomMargin: page.bottomInset
        visible: !page.hasConsoles
        spacing: Theme.space5

        Rectangle {
            Layout.fillWidth: true
            implicitHeight: Theme.space10
            visible: page.consoles.discoveryStatus === ConsolesController.Searching
            radius: Theme.radiusMd
            color: Theme.surface

            ScanIndicator {
                anchors.left: parent.left
                anchors.leftMargin: 14
                anchors.verticalCenter: parent.verticalCenter
            }
        }

        DiscoveryBanner {
            Layout.fillWidth: true
            status: page.consoles.discoveryStatus
            onRetryRequested: page.consoles.retryDiscovery()
        }

        EmptyState {
            id: emptyState

            Layout.fillWidth: true
            Layout.fillHeight: true
            onAddByAddressRequested: addDialog.openEmpty()
        }
    }

    Flickable {
        id: scroller

        anchors.fill: parent
        anchors.topMargin: page.topMargin - page.ringRoom
        anchors.leftMargin: page.sideMargin - page.ringRoom
        anchors.rightMargin: page.sideMargin - page.ringRoom
        anchors.bottomMargin: page.bottomInset
        visible: page.hasConsoles
        contentWidth: width
        contentHeight: content.implicitHeight + 2 * page.ringRoom
        clip: true
        boundsBehavior: Flickable.StopAtBounds

        T.ScrollBar.vertical: ThinScrollBar {}

        ColumnLayout {
            id: content

            x: page.ringRoom
            y: page.ringRoom
            width: scroller.width - 2 * page.ringRoom
            spacing: 0

            DiscoveryBanner {
                Layout.fillWidth: true
                Layout.bottomMargin: 22
                status: page.consoles.discoveryStatus
                onRetryRequested: page.consoles.retryDiscovery()
            }

            Grid {
                Layout.fillWidth: true
                columns: page.columnCount
                columnSpacing: page.cardGap
                rowSpacing: page.cardGap

                StatusCount {
                    width: page.columnWidth
                    status: "ready"
                    label: "Pronto"
                    count: page.consoles.model.readyCount
                }

                StatusCount {
                    width: page.columnWidth
                    status: "standby"
                    label: "Em repouso"
                    count: page.consoles.model.standbyCount
                }

                StatusCount {
                    width: page.columnWidth
                    status: "unpaired"
                    label: "Não pareado"
                    count: page.consoles.model.unpairedCount
                }

                // The design gives the toggle a whole cell beside the counters
                // in a wide window; a narrow one keeps it in the list header.
                Item {
                    width: page.columnWidth
                    height: Theme.space10
                    visible: page.columnCount >= 4

                    ViewToggle {
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        mode: page.settings.consoleView
                        onActivated: mode => page.settings.consoleView = mode
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: 22
                Layout.bottomMargin: Theme.space4
                Layout.leftMargin: 2
                spacing: Theme.space2

                AppText {
                    Layout.alignment: Qt.AlignVCenter
                    text: "Lista de consoles"
                    textStyle: "overline"
                    color: Theme.textSubtle
                    Accessible.role: Accessible.Heading
                }

                Item {
                    Layout.fillWidth: true
                }

                ViewToggle {
                    visible: page.columnCount < 4
                    mode: page.settings.consoleView
                    onActivated: mode => page.settings.consoleView = mode
                }
            }

            FocusScope {
                id: cardsArea

                Layout.fillWidth: true
                implicitHeight: grid.implicitHeight
                activeFocusOnTab: true
                Accessible.role: Accessible.List
                Accessible.name: "Consoles"
                Keys.onPressed: event => page.handleCardKey(event)

                Grid {
                    id: grid

                    columns: page.listMode ? 1 : page.columnCount
                    columnSpacing: page.cardGap
                    rowSpacing: page.cardGap

                    Repeater {
                        id: cards

                        model: page.consoles.model

                        delegate: ConsoleCard {
                            id: consoleCard

                            width: page.listMode ? cardsArea.width : page.columnWidth
                            height: page.cardHeight
                            listMode: page.listMode
                            focused: cardsArea.activeFocus && consoleCard.index === page.currentIndex
                            psnSignedIn: page.consoles.psnSignedIn
                            onPlayRequested: page.consoles.play(consoleCard.key)
                            onWakeRequested: page.consoles.wake(consoleCard.key)
                            onCancelWakeRequested: page.consoles.cancelWake(consoleCard.key)
                            onPairRequested: pairingDialog.openFor(consoleCard.key, consoleCard.name)
                            onPairOverInternetRequested: page.consoles.pairOverInternet(consoleCard.key)
                            onRefreshRequested: page.consoles.refresh(consoleCard.key)
                            onMenuRequested: anchor => cardMenu.openFor(consoleCard, anchor)
                        }
                    }

                    AddConsoleTile {
                        id: addTile

                        width: page.listMode ? cardsArea.width : page.columnWidth
                        height: page.cardHeight
                        listMode: page.listMode
                        focused: cardsArea.activeFocus && page.currentIndex === cards.count
                        onClicked: addDialog.openEmpty()
                    }
                }
            }
        }
    }

    PopupMenu {
        id: cardMenu

        property string consoleKey
        property string consoleName
        property bool consoleSaved
        property bool consolePaired
        property bool consoleInternet
        property bool consolePsnOnly
        property bool consolePlayable

        function openFor(card, anchor) {
            cardMenu.consoleKey = card.key;
            cardMenu.consoleName = card.name;
            cardMenu.consoleSaved = card.saved;
            cardMenu.consolePaired = card.paired;
            cardMenu.consoleInternet = card.internetOffered;
            cardMenu.consolePsnOnly = card.psnOnly;
            cardMenu.consolePlayable = card.status === "ready" || card.internetOffered;
            cardMenu.parent = anchor;
            cardMenu.x = anchor.width - cardMenu.width;
            cardMenu.y = anchor.height + Theme.space1;
            cardMenu.open();
        }

        MenuRow {
            text: "Transmitir só a tela"
            iconName: "monitor-play"
            visible: cardMenu.consolePlayable
            height: visible ? implicitHeight : 0
            onTriggered: page.consoles.playScreenOnly(cardMenu.consoleKey)
        }

        MenuRow {
            text: "Jogar pela internet"
            iconName: "network"
            visible: cardMenu.consoleInternet
            height: visible ? implicitHeight : 0
            onTriggered: page.consoles.playOverInternet(cardMenu.consoleKey)
        }

        MenuRow {
            text: "Parear pela internet"
            iconName: "network"
            visible: cardMenu.consolePsnOnly
            height: visible ? implicitHeight : 0
            onTriggered: page.consoles.pairOverInternet(cardMenu.consoleKey)
        }

        MenuRow {
            text: "Parear"
            iconName: "link-2"
            visible: !cardMenu.consolePsnOnly
            height: visible ? implicitHeight : 0
            enabled: !cardMenu.consolePaired
            onTriggered: pairingDialog.openFor(cardMenu.consoleKey, cardMenu.consoleName)
        }

        MenuRow {
            text: "Renomear"
            iconName: "pencil"
            visible: !cardMenu.consolePsnOnly
            height: visible ? implicitHeight : 0
            onTriggered: renameDialog.openFor(cardMenu.consoleKey, cardMenu.consoleName)
        }

        MenuRow {
            text: "Endereço fora de casa…"
            iconName: "network"
            visible: !cardMenu.consolePsnOnly
            height: visible ? implicitHeight : 0
            enabled: cardMenu.consoleSaved
            onTriggered: remoteAddressDialog.openFor(cardMenu.consoleKey, cardMenu.consoleName)
        }

        MenuRow {
            text: "Esquecer"
            iconName: "trash"
            danger: true
            enabled: cardMenu.consoleSaved
            onTriggered: forgetDialog.openFor(cardMenu.consoleKey, cardMenu.consoleName)
        }
    }

    RenameDialog {
        id: renameDialog

        onRenameRequested: (key, name) => page.consoles.rename(key, name)
    }

    RemoteAddressDialog {
        id: remoteAddressDialog

        consoles: page.consoles
    }

    ForgetDialog {
        id: forgetDialog

        onForgetRequested: key => page.consoles.forget(key)
    }

    AddByAddressDialog {
        id: addDialog

        consoles: page.consoles
        onAdded: key => page.focusCard(key)
    }

    PairingDialog {
        id: pairingDialog

        consoles: page.consoles
        onPaired: (key, name) => page.toastRequested("ready", `${name} pareado`,
                                                      "Ele já aparece na lista de consoles.")
    }
}
