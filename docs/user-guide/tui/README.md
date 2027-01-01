<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Terminal console guide

`i2pd-tui` connects to a running OpenI2Pd router on the same machine.
Start with the [one-page view map](../terminal-interface.md) or
[connect and inspect a router](getting-started.md). These pages cover
the client whose `--help` lists `--keymap`, `--theme` and `--no-preferences`.

| I want to… | Read |
|---|---|
| Start the right client for my router or service | [Getting started](getting-started.md) |
| Read a summary as JSON or apply a single change without opening the console | [Single commands and exit codes](../command-line.md) |
| Select rows, search, read details and submit a form | [Navigation and forms](navigation.md) |
| Look up a key for a specific view | [Default keybindings](default-keybindings.md) |
| Use motions, counts, visual selection and modal field editing | [Vi mode](vi-mode.md) |
| Use Control and Meta shortcuts, incremental search and the kill ring | [Emacs mode](emacs-mode.md) |
| Find an action by name or use the command palette | [Command reference](commands.md) |
| Save settings, reassign keys or recover the defaults | [Customization](customization.md) |
| Choose colors, a layout or dashboard sections | [Themes and layout](themes.md) |
| Rely on text cues, use a different input method or hide the screen | [Accessibility and privacy](accessibility.md) |
| Check terminal requirements, SSH, mouse and paste support | [Terminal compatibility](terminal-compatibility.md) |
| Recover from a connection, input or save problem | [Troubleshooting](troubleshooting.md) |
| Use the optional mail or IRC terminal clients | [Mail](../mail/terminal.md) and [IRC](../irc/README.md) are separate executables, not `i2pd-tui` views |

## Read a shortcut

- `Ctrl-g` and `C-g` mean hold Control while pressing `g`.
  `M-x` means Meta-x. You can press Esc, release it and press `x` in Emacs.
- In `C-x C-s`, press each chord in order. In `gg`, press `g` twice.
  Uppercase and lowercase letters have different meanings.
- `:peers` means press `:`, type `peers`, then press Enter. Commands use
  the same spelling in all [interface languages](../../i18n.md).
- `\ s` means press backslash, then lowercase `s`. This asks the current
  view to handle its original shortcut even when a profile uses the key
  for something else. Check the view first. In Status this opens a
  shutdown prompt, in Services it opens a start prompt and in Torrents
  it changes the sort column.

## Before changing anything

**F2** opens local console preferences. **F9** opens the connected
router's Config view. Saving the keyboard profile leaves the router's
configuration alone. Administrative actions, including some single
keystrokes, can affect other clients immediately.

Keep the endpoint and terminal private. Use **F11** to hide an open
console and **F10** from navigation to quit. Review the
[local IPC contract](../../tui-ipc.md) and
[Windows access rules](../../TUI-WINDOWS.md) for deployment details.
