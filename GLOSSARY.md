# Satorino

## Language

**Manual reload** is one action in a split. It can include multiple providers and ends when the last requested provider finishes. Automatic updates are independent.

**Open channel** is a Twitch channel attached to at least one split in any window, including a background tab or a multi-channel split.

**Watched channel** is a channel in the manual notification list or, when enabled, an **open channel**.

**Baseline** is the first successful live status observation for a **watched channel**. It establishes the previous state without generating a notification.

**Title change** is a change within the same live stream that remains different from the original title after a minute without further observed edits.

**Offline transition** is the first successful offline observation following a live one. A failed poll gives no observation.

**Visible popup emote** is an emote whose cell is at least partially inside the current view. A visible section can contain many emotes outside that view.
