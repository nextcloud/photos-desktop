// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// win-shell: the command lines the Explorer command handler (NextcloudPhotosShell.dll) starts the app with:
// `"…\nextcloud-photos.exe" --upload -- "C:\Photos\IMG_1.jpg" …`. Quoted as CommandLineToArgvW and the MSVC runtime
// read them back; split into several launches when a selection does not fit the 32 767 characters of one command line
// (the running app collects launches that come at once into one Upload dialog). Header-only, no Qt: used by the DLL
// and by the unit tests on every platform.

#pragma once

#include <string>
#include <vector>

namespace ncp::shell {

/// One argument as CommandLineToArgvW reads it back: unquoted when it has no space, tab or quote; otherwise in quotes,
/// with backslashes doubled before a quote and at the end.
inline std::wstring quoteArgument(const std::wstring &argument)
{
    if (!argument.empty() && argument.find_first_of(L" \t\n\v\"") == std::wstring::npos)
        return argument;
    std::wstring result = L"\"";
    for (auto it = argument.begin();; ++it) {
        size_t backslashes = 0;
        while (it != argument.end() && *it == L'\\') {
            ++it;
            ++backslashes;
        }
        if (it == argument.end()) {
            result.append(backslashes * 2, L'\\');
            break;
        }
        if (*it == L'"') {
            result.append(backslashes * 2 + 1, L'\\');
            result.push_back(L'"');
        } else {
            result.append(backslashes, L'\\');
            result.push_back(*it);
        }
    }
    result.push_back(L'"');
    return result;
}

/// The command lines that pass all `paths` to `executable` after `fixed` arguments, each at most `maxLength`
/// characters (a path that alone is too long gets a command line of its own).
inline std::vector<std::wstring> commandLines(const std::wstring &executable, const std::vector<std::wstring> &fixed,
                                              const std::vector<std::wstring> &paths, size_t maxLength = 32000)
{
    std::wstring head = quoteArgument(executable);
    for (const auto &argument : fixed)
        head += L' ' + quoteArgument(argument);
    std::vector<std::wstring> result;
    std::wstring current = head;
    bool hasPath = false;
    for (const auto &path : paths) {
        const std::wstring next = L' ' + quoteArgument(path);
        if (hasPath && current.size() + next.size() > maxLength) {
            result.push_back(current);
            current = head;
            hasPath = false;
        }
        current += next;
        hasPath = true;
    }
    if (hasPath)
        result.push_back(current);
    return result;
}

} // namespace ncp::shell
