# The Studio 192's own mixer: what we know (27/12/2026, Universal Control 3.0.0.51747)

Not documented by PreSonus. Worked out on the studio PC, with Glen's OK, by recording Universal Control as the 192 was switched off and on. Reading is proven on the real one. Changing is proven for a fader, a send, a send mute, mute and pan, on DAW 8 only. Main, preamps, 48V, headphones and modes should work the same way, but haven't been tried.

- PreSonusHardwareAccessService listens on a TCP port that changes (49668, then 49669). `Desk192::findPort` looks up what that process listens on. 127.0.0.1 works.
- Packet: `UC 00 01`, length (LE 16 bit, 6 + data), 2 letter code, who from, who to, data. We're `68 00`. **The 192's mixer changes its number**: `69 00` in the morning, `66 00` after Universal Control restarted. Nothing found says what it is, so `signOn` asks the last one that worked, then 64 to 77 (hex), and takes the one whose settings are a Studio 192's. The others: 65 answers UpdateMidiEndpoints, 67 UpdateDevices, the rest nothing.
- **Use one connection.** The service answers connections one after another (a second or more each) and holds on to closed ones for a minute or two, so four at once missed the 192. One connection can ask every address, 25 ms apart; the answers came in about 1.9 s.
- Sign on: `JM`, JSON length (LE 32 bit), Subscribe with clientInternalName `ucapp`, clientType `PC`, clientOptions `perm users`, clientEncoding 23117 ("ZM"). Nothing else is needed to read.
- Settings: one `ZM`, 4 byte length, zlib, JSON with id `Synchronize`. 3,318 of them, in about 0.3 s, all 0 to 1.
- A change: `PV`, name, 3 zero bytes, LE float. It's sent back in 0.1 to 0.7 s.
- A linked pair (SPDIF, DAW) doesn't move together unless both sides are sent. Its two pans are 0 and 1.
- Lists go as place / (how many - 1). Switches are 0 or 1.

## Scale
Faders and sends: 0.735 is 0 dB and 0.5 is -9, and it's straight from there to 1 (+10). 0.00133 is off. Under -9 nothing has been measured, so `curve` borrows the StudioLive's shape. Preamps: x 60 dB.

## Names
line 1-8 Mic, 9-10 SPDIF, 11-26 ADAT, 27-34 DAW (the PC's outputs). aux 1-4 are Mix 1/2 to 7/8, 5-8 ADAT 1/2 to 7/8. `assign_auxN` 0 is a muted send.

## Left alone
mixscene, mutegroup, resetEQDyn, memab, link, loaded_num, loaded_type, slot_type, tap: they do something when set, and what hasn't been seen.
