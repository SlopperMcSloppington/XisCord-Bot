# XisCord-Bot

XisCord is a native Linux client for Discord bots, built with Qt and Rust. It supports server chat, one-to-one DMs, encrypted server voice calls and optional encrypted token storage.

On Void Linux, extract the desktop build and run `./start-bot`. Select **Offline preview** to explore the interface or log in with a bot token.

Select a voice channel to join. Audio starts automatically after encryption and participant list checks, with the microphone on by default. To check each person’s [verification code](https://support.discord.com/hc/en-us/articles/25968222946071) first, enable **Require participant codes before audio** in **Voice settings** before joining.

Select the envelope to read messages sent to the bot. Press **Ctrl+N** to open a DM by user ID or choose **Message author** on a server message. The inbox lists conversations from this session. Reopen an older chat by user ID to load its history.

Based on [Discord Lite](https://github.com/dosdude1/discord-lite) by Collin Mistr. Voice uses [davey](https://github.com/Snazzah/davey) and [OpenMLS](https://github.com/openmls/openmls). See [credits](CREDITS.md) for the other projects and contributors.

[Setup](packaging/START-HERE.txt) · [Build instructions](BUILDING.md) · [Third-party notices](THIRD-PARTY.txt) · [GNU GPL v3 only](LICENSE) (copyleft)
