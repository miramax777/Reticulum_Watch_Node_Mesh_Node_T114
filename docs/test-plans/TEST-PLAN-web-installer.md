# Test plan: GitHub build, browser installer and storage eraser

What we test:
1. **The GitHub Actions build.** The workflow `.github/workflows/firmware.yml` builds the firmware and the eraser from scratch on GitHub's runner, runs the host tests and publishes the installer page on GitHub Pages.
2. **The installer page.** The question in step 2 must be answered before anything can be installed; with "Anything else" the firmware stays locked until the eraser step is confirmed.
3. **"Write to the node"** (Chrome writes the file onto the `HT-n5262` drive) and **"Download and copy"** — both as an update, which keeps the node's data.
4. **The storage eraser** (part E, destructive and optional): erases the storage, then reopens the drive by itself.

No new watch version is needed: any Reticulim Watch 0.12.x works. The firmware code itself did not change (only comments); the eraser and the build pipeline are new.

What must be running: nothing. Close miniterm and any script on the node's port before part B. Keep **only the node** on USB (unplug A7BB): the page's serial chooser shows every board with the Adafruit USB vendor id, A7BB included.

Windows: **window 3** — Terminal on the Mac in the repository root (`~/IdeaProjects/Reticulum_Watch_Node_Mesh_Node_T114`). **Chrome** — Google Chrome on the Mac. **GitHub** — the repository page in the browser.

## A. Publish and build on GitHub

**A1. GitHub:** Settings → Pages → Build and deployment → Source: choose **GitHub Actions**.

**A2. Window 3:** commit everything and push:
```
git add -A
git commit -m "CI build, browser installer and storage eraser; English documentation"
git push
```
Expected: `git push` ends without an error.

**A3. GitHub:** Actions → the newest run of **Firmware**.
Expected: the jobs `build` and `pages` are green (about 10 minutes for the first run). Inside `build`, the step "No compiler warnings" is green and the step "Build the firmware" ends with a line that starts with `OK:` and contains `app range [0x26000,`.

If a step is red: open it and copy its last 30 lines.

**A4. Chrome:** open https://miramax777.github.io/Reticulum_Watch_Node_Mesh_Node_T114/
Expected: the page "Install Reticulim on a Heltec Mesh Node T114". Under the introduction a line starting with "Firmware 2026-12-…", with "latest build of main" and a commit link.

## B. Update with "Write to the node" (keeps the node's data)

**B1. Chrome, step 2:** choose "Reticulim firmware: I am updating it".
Expected: step 2 gets a tick. Step 4 says "Not needed for an update: the node keeps its data." Step 5 is still dimmed.

**B2. Node:** connect it by USB and press RST twice, quickly.
Expected: a drive `HT-n5262` appears in Finder.

**B3. Chrome, step 3:** tick "I see the HT-n5262 drive".
Expected: step 5 opens; its button "Choose the drive and install" is active.

**B4. Chrome, step 5:** press "Choose the drive and install". In the window that opens choose the drive `HT-n5262` and confirm. When Chrome asks whether the site may edit files, allow it.
Expected: under the buttons a green line that starts with "Written to the HT-n5262 drive". The drive disappears from Finder and the node restarts.
If Chrome refuses the drive or a red line appears: copy the exact text.

**B5. Chrome, step 5:** tick "The drive disappeared and the node restarted".
Expected: step 6 opens; the trace on the left is teal down to step 6.

**B6. Chrome, step 6:** press "Connect to the node", choose the node in the list (it is the only Heltec / T114 / usbmodem entry), then press **INFO**, **RNS** and **CONFIG**.
Expected:
- the console shows `[connected]` and, about a second later, the boot lines;
- the reply to `INFO` contains `DELIVERY 6f447b7c1e8c27fd259e5ed03a848add` — the same address as before, so the update kept the identity;
- the reply to `RNS` contains the word RUNNING;
- `CONFIG` shows your radio settings as before.

**B7. Chrome, step 6:** press "Disconnect".
Expected: `[disconnected]`.

**B8. Watch:** open Reticulim Watch.
Expected: the title reaches "Online" without any pairing code (the bond was kept).

## C. Update with "Download and copy"

**C1. Chrome:** reload the page. Step 2: "Reticulim firmware: I am updating it". Node: press RST twice. Step 3: tick the box.

**C2. Chrome, step 5:** press the file link `reticulim-t114.uf2`.
Expected: the file lands in Downloads (about 1.2 MB).

**C3. Finder:** drag `reticulim-t114.uf2` from Downloads onto the `HT-n5262` drive.
Expected: the drive disappears and the node restarts. A message from Finder that the copy could not be completed is normal here.

**C4. Window 3:** check that the node works and kept its address:
```
bash firmware/t114-console.sh
```
Type `INFO` and press Enter.
Expected: the reply contains `DELIVERY 6f447b7c1e8c27fd259e5ed03a848add`. Leave miniterm with Ctrl+].

## D. The gate (no node needed)

**D1. Chrome:** reload the page. Without answering step 2, try to click the buttons and file links in steps 4 and 5.
Expected: steps 3–6 are dimmed with "(answer the steps above first)" and nothing reacts.

**D2. Chrome, step 2:** choose "Anything else, or I am not sure", then tick step 3.
Expected: step 4 opens with the red warning and "Choose the drive and erase". Step 5 stays dimmed.

**D3. Chrome, step 4:** tick "The node showed Done and the HT-n5262 drive is back" (without running the eraser, only to see the gate).
Expected: step 5 opens. Untick it again: step 5 is dimmed again.

## E. The storage eraser (destructive, optional)

**Only if you accept a fresh node:** the eraser deletes the node's identity, so the node gets a **new LXMF address** (Sideband and other contacts must learn it again from its announce), the watch has to be paired again, and the inbox, contacts, radio, telemetry and beacon settings and the name go back to defaults. You can also postpone this part until a spare node is at hand.

**E1. Chrome:** reload the page. Step 2: "Anything else, or I am not sure". Node: press RST twice. Step 3: tick the box.

**E2. Chrome, step 4:** press "Choose the drive and erase", choose the `HT-n5262` drive, allow editing.
Expected:
- the page shows a green line starting with "Written to the HT-n5262 drive";
- the drive disappears;
- the node's screen shows "RETICULIM ERASER", "Erasing 22 pages" with a progress bar, then "Done: N erased" (N between 1 and 22), "Opening UF2 drive", "Now copy firmware";
- the green LED blinks fast while erasing and is lit at the end;
- after about five seconds the `HT-n5262` drive appears again by itself.

**E3. Chrome, step 4:** tick "The node showed Done and the HT-n5262 drive is back". **Step 5:** "Choose the drive and install", choose `HT-n5262`.
Expected: as in B4.

**E4. Chrome, step 5:** tick the box. **Step 6:** Connect, then **INFO**, **RNS**, then type `RING` in the command field and press Enter.
Expected:
- the reply to `INFO` shows a **different** `DELIVERY` address than `6f447b7c1e8c27fd259e5ed03a848add`;
- the reply to `RNS` contains the word RUNNING;
- the reply to `RING` contains `messages=0` and `contacts=0`;
- `CONFIG` shows the defaults: `freq=868300000`, `txp=14`, `air=1.0`.

**E5. Watch:** Settings → Device pairing → "Forget node". Restart the watch fully (bottom button 5 s → "Restart"). Then Settings → Device pairing → "Search" → "RNode Reticulim"; on the node press USER, compare the codes, tap "Done" on the watch and hold USER for 2 s.
Expected: the watch reaches "Online".

**E6 (optional). Eraser twice:** run E1–E2 once more.
Expected: the screen says "Done: 0 erased" (the pages are already blank) and the drive comes back.

## Wrap-up

- Chrome step 6: "Disconnect" if connected.
- Window 3: if miniterm is open, Ctrl+]. Then:
```
ps aux | grep -E "rnsd|[Ss]ideband|lora_peer|voice_capture|miniterm" | grep -v grep
```
Expected: empty.
- Plug A7BB back in if you need it.

## What to send back

- A3: green or red; for a red step, its last 30 lines.
- A4: the "Firmware …" line from the page.
- B4 and E2/E3: the line under the buttons (green or red), word for word.
- B6 / C4 / E4: the replies to `INFO`, `RNS` (and `RING`, `CONFIG` for E4).
- B8 / E5: whether the watch reached "Online".
- E2: what the node's screen showed, and whether the drive came back by itself.
- Anything that looked wrong on the page (a screenshot is enough).
