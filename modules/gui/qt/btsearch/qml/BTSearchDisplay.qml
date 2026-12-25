/*****************************************************************************
 * Copyright (C) 2026 VLC authors and VideoLAN
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * ( at your option ) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston MA 02110-1301, USA.
 *****************************************************************************/
import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts

import VLC.MainInterface
import VLC.Util
import VLC.Widgets as Widgets
import VLC.Style
import VLC.Playlist
import VLC.BTSearch

Widgets.PageExt {
    id: root

    title: qsTr("BT Search")

    hasGridListMode: false
    isSearchable: true

    readonly property int colSize: VLCStyle.dp(90, VLCStyle.scale)
    readonly property int colSeeds: VLCStyle.dp(60, VLCStyle.scale)
    readonly property int colLeech: VLCStyle.dp(75, VLCStyle.scale)
    readonly property int colSource: VLCStyle.dp(120, VLCStyle.scale)

    function setCurrentItemFocus(reason) {
        searchField.forceActiveFocus(reason)
    }

    function playMagnet(magnet) {
        if (magnet.length)
            MainPlaylistController.append([magnet], true)
    }

    function copyMagnet(magnet) {
        clipboardHelper.text = magnet
        clipboardHelper.selectAll()
        clipboardHelper.copy()
    }

    BTSearchModel {
        id: searchModel
    }

    Timer {
        id: searchDebounce
        interval: 400
        onTriggered: searchModel.search(searchField.text)
    }

    TextEdit {
        id: clipboardHelper
        visible: false
    }

    contentItem: FocusScope {
        focus: true

        Column {
            anchors.fill: parent

            FocusScope {
                id: searchRow

                width: parent.width
                height: searchField.height + VLCStyle.margin_normal * 2
                focus: true

                Navigation.parentItem: root
                Navigation.downItem: resultsList

                RowLayout {
                    anchors.centerIn: parent
                    width: parent.width * 0.85
                    spacing: VLCStyle.margin_normal

                    Widgets.TextFieldExt {
                        id: searchField

                        Layout.fillWidth: true
                        focus: true
                        Layout.preferredHeight: VLCStyle.dp(32, VLCStyle.scale)
                        placeholderText: qsTr("Search torrents")
                        selectByMouse: true

                        onTextChanged: searchDebounce.restart()
                        onAccepted: searchModel.search(text)

                        Keys.priority: Keys.AfterItem
                        Keys.onPressed: (event) => searchRow.Navigation.defaultKeyAction(event)

                        onActiveFocusChanged: {
                            MainCtx.useGlobalShortcuts = !activeFocus
                        }
                    }

                    Widgets.ComboBoxExt {
                        id: providerCombo

                        Layout.preferredWidth: VLCStyle.dp(160, VLCStyle.scale)
                        model: searchModel.providerList
                        textRole: "title"
                        valueRole: "id"

                        onCurrentValueChanged: {
                            searchModel.providerFilter = currentValue
                            MainCtx.setSettingValue("btsearch/provider", currentValue)
                        }

                        Component.onCompleted: {
                            const saved = MainCtx.settingValue("btsearch/provider", "")
                            const idx = find(saved)
                            if (idx >= 0)
                                currentIndex = idx
                        }
                    }
                }
            }

            RowLayout {
                id: headerRow

                width: parent.width
                height: visible ? VLCStyle.dp(24, VLCStyle.scale) : 0
                visible: searchModel.count > 0
                spacing: VLCStyle.margin_normal

                Widgets.ListSubtitleLabel {
                    Layout.fillWidth: true
                    Layout.leftMargin: VLCStyle.margin_normal
                    text: qsTr("Name")
                }
                Widgets.ListSubtitleLabel {
                    Layout.preferredWidth: root.colSize
                    text: qsTr("Size")
                    horizontalAlignment: Text.AlignRight
                }
                Widgets.ListSubtitleLabel {
                    Layout.preferredWidth: root.colSeeds
                    text: qsTr("Seeds")
                    horizontalAlignment: Text.AlignRight
                }
                Widgets.ListSubtitleLabel {
                    Layout.preferredWidth: root.colLeech
                    text: qsTr("Leechers")
                    horizontalAlignment: Text.AlignRight
                }
                Widgets.ListSubtitleLabel {
                    Layout.preferredWidth: root.colSource
                    Layout.rightMargin: VLCStyle.margin_normal
                    text: qsTr("Source")
                }
            }

            Widgets.ListSubtitleLabel {
                id: statusLabel

                width: parent.width
                height: visible ? implicitHeight + VLCStyle.margin_small : 0
                horizontalAlignment: Text.AlignHCenter
                visible: text.length > 0
                text: {
                    if (searchModel.searching)
                        return qsTr("Searching…")
                    if (searchModel.count === 0 && searchField.text.length > 0)
                        return qsTr("No results")
                    return ""
                }
            }

            ListView {
                id: resultsList

                width: parent.width
                height: parent.height - searchRow.height - headerRow.height - statusLabel.height
                clip: true
                model: searchModel
                focus: true

                Navigation.parentItem: root
                Navigation.upItem: searchField

                ScrollBar.vertical: Widgets.ScrollBarExt {}

                delegate: Item {
                    id: delegate

                    required property int index
                    required property string name
                    required property string size
                    required property string seeds
                    required property string leechers
                    required property string source
                    required property string magnet

                    width: ListView.view ? ListView.view.width : 0
                    height: VLCStyle.dp(44, VLCStyle.scale)

                    Rectangle {
                        anchors.fill: parent
                        color: delegateMouseArea.containsMouse ? root.Theme.bg.secondary : "transparent"
                    }

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: VLCStyle.margin_normal
                        anchors.rightMargin: VLCStyle.margin_normal
                        spacing: VLCStyle.margin_normal

                        Widgets.ListLabel {
                            Layout.fillWidth: true
                            text: delegate.name
                            elide: Text.ElideRight
                        }
                        Widgets.ListSubtitleLabel {
                            Layout.preferredWidth: root.colSize
                            text: delegate.size
                            horizontalAlignment: Text.AlignRight
                        }
                        Widgets.ListSubtitleLabel {
                            Layout.preferredWidth: root.colSeeds
                            text: delegate.seeds
                            horizontalAlignment: Text.AlignRight
                        }
                        Widgets.ListSubtitleLabel {
                            Layout.preferredWidth: root.colLeech
                            text: delegate.leechers
                            horizontalAlignment: Text.AlignRight
                        }
                        Widgets.ListSubtitleLabel {
                            Layout.preferredWidth: root.colSource
                            text: delegate.source
                            elide: Text.ElideRight
                        }
                    }

                    MouseArea {
                        id: delegateMouseArea
                        anchors.fill: parent
                        hoverEnabled: true
                        acceptedButtons: Qt.LeftButton | Qt.RightButton

                        onDoubleClicked: (mouse) => {
                            if (mouse.button === Qt.LeftButton)
                                root.playMagnet(delegate.magnet)
                        }
                        onClicked: (mouse) => {
                            if (mouse.button === Qt.RightButton)
                                contextMenu.popup()
                        }
                    }

                    Controls.Menu {
                        id: contextMenu

                        Controls.MenuItem {
                            text: qsTr("Play")
                            onTriggered: root.playMagnet(delegate.magnet)
                        }
                        Controls.MenuItem {
                            text: qsTr("Add to playlist")
                            onTriggered: MainPlaylistController.append([delegate.magnet], false)
                        }
                        Controls.MenuItem {
                            text: qsTr("Copy magnet link")
                            onTriggered: root.copyMagnet(delegate.magnet)
                        }
                    }
                }
            }
        }
    }
}
