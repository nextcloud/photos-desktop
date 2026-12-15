// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

.pragma library

// Automation (see AutomationRegistry.qml): the photo stages that exist (ViewerStage.qml adds itself while automation
// is on) and the `stage` command that drives one of them (in Automation.qml's table, so it is there before the first
// viewer opens):
//
//   stage [library|local|public|guest] <command>
//
// Without a name: the stage created last that is on screen. The commands are ViewerStage.automation()'s (state,
// zoom-in, zoom-out, fit, actual, zoom <factor>, next, previous, chrome [show|hide], live), and `stage mute [on|off]`,
// which mutes the video sound of every stage, also of those opened later (never play sound on a machine in use).

var stages = []
var muted = false

function add(stage) {
    stages.push(stage)
    stage.muted = muted
}

function remove(stage) {
    const index = stages.indexOf(stage)
    if (index >= 0)
        stages.splice(index, 1)
}

function find(name) {
    for (let i = stages.length - 1; i >= 0; --i) {
        if (name.length > 0 ? stages[i].automationName === name : stages[i].visible)
            return stages[i]
    }
    return null
}

function run(argument) {
    const parts = argument.split(" ")
    if (parts[0] === "mute") {
        muted = parts[1] !== "off"
        stages.forEach(stage => stage.muted = muted)
        return muted ? "muted" : "not muted"
    }
    let name = ""
    if (["library", "local", "public", "guest"].includes(parts[0]))
        name = parts.shift()
    const stage = find(name)
    return stage ? stage.automation(parts.join(" ")) : "no stage"
}
