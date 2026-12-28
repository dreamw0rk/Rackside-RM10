# Agent access on Mac

[Prizma](../../README.md) · [Русская инструкция и команды](../../src/rackside-native/agent/README.md) · [Implementation](../../src/rackside-native/agent)

MCP support is optional. With access **off**, the agent cannot request a screen image or send input to the RM10. You can use Prizma without configuring an agent.

> **Scope of access**
> A requested frame contains the entire HDMI desktop of the connected computer. Windows over Citrix, notifications and other applications may be visible. The MCP client can send that content to its provider. Use an authorized session, close unrelated windows and keep credentials and verification codes out of the task.

## Check the helper offline

From the extracted Mac release folder, run

```sh
codesign --verify --deep --strict "Prizma Daily 0.41.app"
python3 -IB check-mcp.py "Prizma Daily 0.41.app"
```

This reads status and checks the 11 tools exposed by the bundled stdio helper. It does not register a client, open a KVM session or ask for control. Before local authorization the expected state is `off`.

## Register only when needed

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="images/mcp-dark.webp">
  <img width="590" src="images/mcp-light.webp" alt="MCP settings with the Codex and Claude Code choices, copy command, time limit and stop key">
</picture>

1. Move the app to its final location. The helper lives at `Contents/Helpers/prizma-mcp` inside it.
2. Open **Prizma → Настройки… → MCP** with **⌘,**. Choose **Codex** or **Claude Code**. **Скопировать** copies the registration command with the correct path. Nothing runs automatically.
3. Review the command. If you want to register, run it in Terminal on the same Mac. For Claude Code, use the intended project directory. Open a fresh client session and check `prizma_status`.

Moving or renaming Prizma later changes the helper path. Copy the updated command from the new location. See [registration and removal](../../src/rackside-native/agent/README.md#удаление-регистрации) for the exact commands.

## Approve a single session

In a connected session, choose **MCP** in the bottom bar. You have 90 seconds to receive a request. Have the client request **view** first and show you the six-character code. Compare the code, target computer and requested mode in Prizma. Decline any unexpected request or mismatch.

| View | Control |
| :--- | :--- |
| ![View approval on sample data](images/view.webp) | ![Control approval on sample data](images/control.webp) |
| The agent can request a frame and locate visible text in it. | The agent can also send keyboard and mouse input when remote input is enabled. |

The codes in the illustrations are examples. Control needs a fresh request and approval. The approved client cannot silently upgrade a view session. Permission lasts up to five minutes for that client process.

![The session banner shows the mode, countdown and Stop button on a synthetic desktop](images/active.webp)

## Stop access

Press **Esc** in Prizma or click **Стоп**. Losing focus pauses operations and invalidates the previous frame. Ending the KVM session revokes access. Removing the client registration is a separate step.

There is no MCP service in Prizma Mobile 0.7.0.
