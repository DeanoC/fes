# Game Boy Advance SRAM on Kit A

A fresh Tenfoot entry booted the 8 MiB *Wario Land 4* cartridge with the
stock MiSTer `GBA_20260530.rbf`. The two save slots initially showed No
Data. I selected File B on Hard and stopped to native MENU. The runtime
published a 32 KiB SRAM record for the library entry and ROM digest.

A second Tenfoot launch found the same record byte for byte. The game
showed File B on Hard at Entry Passage and loaded into Entry Passage when
selected. The second Stop also returned to MENU. Kit A restored its
designated software bundle on the same boot.

[Empty slots](01-empty-slots.jpg) · [Native MENU after Stop](02-native-menu.jpg) ·
[File B after relaunch](03-file-b-hard.jpg) · [Loaded Entry Passage](04-entry-passage.jpg)

[Validation receipt](result.json) records the first bring-up run at
`5314baa2b`. The PR discussion records acceptance on the reviewed commit.
