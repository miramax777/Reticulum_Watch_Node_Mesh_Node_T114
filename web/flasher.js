// Reticulim installer page: a guided flow that will not offer the firmware before the question
// "what is on the node now?" is answered and, for any other firmware, before the eraser has run.
//
// Two ways to put a UF2 file on the node's bootloader drive (HT-n5262):
//   - "Write to the node": the File System Access API (Chrome, Edge). The user picks the drive;
//     the page checks INFO_UF2.TXT (board HT-n5262, SoftDevice S140 6.1.1) and writes the file.
//     The bootloader takes UF2 blocks whatever the file is called and restarts when it has all of
//     them, so an error while closing the file at the very end is expected.
//   - "Download and copy": a plain link; the user drags the file onto the drive.
// Step 6 opens the node's USB console with Web Serial at 115200 baud. Never 1200 baud: closing a
// port opened at 1200 baud is the "touch" that restarts the node into serial DFU.
"use strict";

const FILES = {
  eraser: { file: "reticulim-t114-eraser.uf2", title: "the eraser" },
  firmware: { file: "reticulim-t114.uf2", title: "the firmware" },
};
const BOARD_ID = "HT-n5262";
const SOFTDEVICE = /S140\s+6\.1\.1/;
const UF2_MAGIC0 = 0x0a324655;
const UF2_MAGIC1 = 0x9e5d5157;
const UF2_FAMILY_NRF52840 = 0xada52840;

const $ = (id) => document.getElementById(id);
const state = { answer: null, drive: false, erased: false, installed: false };
let manifest = null;
const downloads = {}; // kind -> Promise<ArrayBuffer>

// ---------------------------------------------------------------- flow
function stepStates() {
  const s = {};
  s.need = state.answer ? "done" : "open"; // information only
  s.ask = state.answer ? "done" : "active";
  s.drive = !state.answer ? "locked" : state.drive ? "done" : "active";
  if (state.answer === "update") s.erase = "skipped";
  else s.erase = !state.drive ? "locked" : state.erased ? "done" : "active";
  const ready = state.drive && (state.answer === "update" || state.erased);
  s.install = !ready ? "locked" : state.installed ? "done" : "active";
  s.check = !state.installed ? "locked" : "done";
  return s;
}

function render() {
  const s = stepStates();
  for (const section of document.querySelectorAll(".step")) {
    section.dataset.state = s[section.dataset.step];
    section.toggleAttribute("inert", s[section.dataset.step] === "locked");
  }
  document.body.dataset.answer = state.answer || "";
  const eraseOpen = s.erase === "active";
  const installOpen = s.install === "active" || s.install === "done";
  $("write-eraser").disabled = !eraseOpen;
  $("write-firmware").disabled = !installOpen;
  setLink($("download-eraser"), eraseOpen || s.erase === "done", "eraser");
  setLink($("download-firmware"), installOpen, "firmware");
  $("confirm-drive").checked = state.drive;
  $("confirm-erase").checked = state.erased;
  $("confirm-install").checked = state.installed;
}

function setLink(a, enabled, kind) {
  if (enabled) {
    a.href = fileUrl(kind);
    a.removeAttribute("aria-disabled");
    a.tabIndex = 0;
  } else {
    a.removeAttribute("href");
    a.setAttribute("aria-disabled", "true");
    a.tabIndex = -1;
  }
}

function fileUrl(kind) {
  const entry = (manifest && manifest[kind]) || FILES[kind];
  return "firmware/" + entry.file;
}

function wireFlow() {
  for (const input of document.querySelectorAll('input[name="answer"]')) {
    input.addEventListener("change", () => {
      const changed = state.answer && state.answer !== input.value;
      state.answer = input.value;
      if (changed) {
        state.erased = false;
        state.installed = false;
      }
      render();
      $("step-drive").scrollIntoView({ behavior: smooth(), block: "start" });
    });
  }
  $("confirm-drive").addEventListener("change", (e) => {
    state.drive = e.target.checked;
    if (!state.drive) { state.erased = false; state.installed = false; }
    render();
  });
  $("confirm-erase").addEventListener("change", (e) => {
    state.erased = e.target.checked;
    if (!state.erased) state.installed = false;
    render();
  });
  $("confirm-install").addEventListener("change", (e) => {
    state.installed = e.target.checked;
    render();
    if (state.installed) $("step-check").scrollIntoView({ behavior: smooth(), block: "start" });
  });
}

function smooth() {
  return window.matchMedia("(prefers-reduced-motion: reduce)").matches ? "auto" : "smooth";
}

// ---------------------------------------------------------------- build information
async function loadManifest() {
  const build = $("build");
  try {
    const res = await fetch("firmware/manifest.json", { cache: "no-store" });
    if (!res.ok) throw new Error("HTTP " + res.status);
    manifest = await res.json();
    build.textContent = "";
    const strong = document.createElement("strong");
    strong.textContent = "Firmware " + manifest.version;
    build.append(strong, document.createTextNode(", " + manifest.kind + ", built " + manifest.date + " from "));
    const link = document.createElement("a");
    link.href = manifest.source;
    link.textContent = "commit " + String(manifest.commit).slice(0, 7);
    build.append(link, document.createTextNode("."));
  } catch (e) {
    build.textContent = "Build information is not available (" + e.message + "). The file links below still work if the files are next to this page.";
  }
  render();
}

function download(kind) {
  if (!downloads[kind]) {
    downloads[kind] = (async () => {
      const res = await fetch(fileUrl(kind), { cache: "no-store" });
      if (!res.ok) throw new Error("Could not download " + FILES[kind].file + " (HTTP " + res.status + ").");
      const data = await res.arrayBuffer();
      checkUf2(data, kind);
      const expected = manifest && manifest[kind] && manifest[kind].sha256;
      if (expected && crypto.subtle) {
        const digest = hex(await crypto.subtle.digest("SHA-256", data));
        if (digest !== expected) throw new Error("The downloaded " + FILES[kind].title + " does not match its checksum. Reload the page and try again.");
      }
      return data;
    })();
    downloads[kind].catch(() => { delete downloads[kind]; });
  }
  return downloads[kind];
}

function hex(buffer) {
  return Array.from(new Uint8Array(buffer), (b) => b.toString(16).padStart(2, "0")).join("");
}

function checkUf2(data, kind) {
  const view = new DataView(data);
  const ok = data.byteLength >= 512 && data.byteLength % 512 === 0 &&
    view.getUint32(0, true) === UF2_MAGIC0 && view.getUint32(4, true) === UF2_MAGIC1 &&
    view.getUint32(28, true) === UF2_FAMILY_NRF52840;
  if (!ok) throw new Error("The downloaded " + FILES[kind].title + " is not an nRF52840 UF2 file.");
}

// ---------------------------------------------------------------- "Write to the node"
function status(el, kind, text) {
  el.dataset.kind = kind;
  el.textContent = text;
}

async function readDriveInfo(dir) {
  let text;
  try {
    const handle = await dir.getFileHandle("INFO_UF2.TXT");
    text = await (await handle.getFile()).text();
  } catch (e) {
    throw new Error("That folder is not a UF2 bootloader drive: it has no INFO_UF2.TXT. Choose the drive named " + BOARD_ID + ".");
  }
  const board = (text.match(/Board-ID:\s*(\S+)/i) || [])[1];
  if (!board) throw new Error("INFO_UF2.TXT on that drive names no board. Choose the drive named " + BOARD_ID + ".");
  if (board.toLowerCase() !== BOARD_ID.toLowerCase())
    throw new Error("That drive belongs to another board (Board-ID " + board + "). This firmware is only for the Heltec T114 (" + BOARD_ID + ").");
  const sd = (text.match(/SoftDevice:\s*([^\r\n]+)/i) || [])[1];
  if (sd && !SOFTDEVICE.test(sd))
    throw new Error("The node's bootloader reports SoftDevice " + sd.trim() + "; this firmware needs S140 6.1.1.");
  return { board, softdevice: sd ? sd.trim() : "not reported" };
}

async function writeToDrive(kind, button, statusEl) {
  if (!("showDirectoryPicker" in window)) {
    status(statusEl, "error", "This browser cannot write to the drive. Use Download and copy, or open this page in Chrome or Edge on a computer.");
    return;
  }
  button.disabled = true;
  const pending = download(kind); // started before the picker, finished while the user chooses
  pending.catch(() => {});
  try {
    status(statusEl, "busy", "Choose the " + BOARD_ID + " drive in the window that opens, then allow editing.");
    const dir = await window.showDirectoryPicker({ id: "ht-n5262", mode: "readwrite" });
    const info = await readDriveInfo(dir);
    status(statusEl, "busy", "Downloading " + FILES[kind].title + "…");
    const data = await pending;
    status(statusEl, "busy", "Writing " + FILES[kind].title + " (" + Math.round(data.byteLength / 1024) + " KB) to the node…");
    const handle = await dir.getFileHandle(FILES[kind].file, { create: true });
    const writable = await handle.createWritable();
    await writable.write(data);
    let late = null;
    try {
      await writable.close();
    } catch (e) {
      late = e; // the bootloader restarts as soon as it has the last block
    }
    const next = kind === "eraser"
      ? "Now watch the node: it erases and opens the drive again in a few seconds."
      : "Now watch the node: the drive disappears and the new firmware starts.";
    status(statusEl, "ok", "Written to the " + info.board + " drive" + (late ? " (the drive went away while closing, as expected)" : "") + ". " + next);
  } catch (e) {
    if (e && e.name === "AbortError") status(statusEl, "busy", "No drive chosen. Press the button again when the drive is there.");
    else if (e && (e.name === "SecurityError" || e.name === "NotAllowedError"))
      status(statusEl, "error", "The browser did not allow writing to that drive (" + e.message + "). Use Download and copy instead.");
    else status(statusEl, "error", (e && e.message) || String(e));
  } finally {
    render();
  }
}

// ---------------------------------------------------------------- USB console (Web Serial)
const serial = { port: null, reader: null, open: false };

function consoleAppend(text) {
  const out = $("console");
  out.textContent += text;
  if (out.textContent.length > 20000) out.textContent = out.textContent.slice(-15000);
  out.scrollTop = out.scrollHeight;
}

function serialButtons() {
  for (const id of ["serial-info", "serial-rns", "serial-config", "serial-disconnect", "serial-command"]) $(id).disabled = !serial.open;
  $("serial-connect").disabled = serial.open;
}

async function serialConnect() {
  if (!("serial" in navigator)) {
    consoleAppend("This browser has no Web Serial. Use Chrome or Edge on a computer, or any serial terminal at 115200 baud.\n");
    return;
  }
  try {
    serial.port = await navigator.serial.requestPort({ filters: [{ usbVendorId: 0x239a }] });
    await serial.port.open({ baudRate: 115200 }); // never 1200: see the note at the top
    await serial.port.setSignals({ dataTerminalReady: true }).catch(() => {});
    serial.open = true;
    serialButtons();
    consoleAppend("[connected]\n");
    readLoop(serial.port);
  } catch (e) {
    if (e && e.name !== "NotFoundError") consoleAppend("[could not open the port: " + e.message + "]\n");
    serial.port = null;
  }
}

// Owns the port while it is open; closes it after the reader is released (a cancel from
// serialClose ends the read, a pulled cable ends it with an error).
async function readLoop(port) {
  const decoder = new TextDecoder();
  while (serial.port === port && port.readable) {
    const reader = port.readable.getReader();
    serial.reader = reader;
    try {
      for (;;) {
        const { value, done } = await reader.read();
        if (done) break;
        consoleAppend(decoder.decode(value, { stream: true }).replace(/\r/g, ""));
      }
    } catch (e) {
      if (serial.port === port) consoleAppend("\n[the node went away: " + e.message + "]\n");
      break;
    } finally {
      reader.releaseLock();
      serial.reader = null;
    }
  }
  try { await port.close(); } catch (e) { /* already closed */ }
  if (serial.port === port) {
    serial.port = null;
    serial.open = false;
    serialButtons();
    consoleAppend("[disconnected]\n");
  }
}

async function serialSend(line) {
  if (!serial.open || !serial.port.writable) return;
  const writer = serial.port.writable.getWriter();
  try {
    consoleAppend("> " + line + "\n");
    await writer.write(new TextEncoder().encode(line + "\n"));
  } finally {
    writer.releaseLock();
  }
}

async function serialClose() {
  if (!serial.port) return;
  serial.port = null; // readLoop sees this and closes the port once its reader is released
  serial.open = false;
  serialButtons();
  try { if (serial.reader) await serial.reader.cancel(); } catch (e) { /* already closed */ }
  consoleAppend("[disconnected]\n");
}

function wireSerial() {
  $("serial-connect").addEventListener("click", serialConnect);
  $("serial-disconnect").addEventListener("click", serialClose);
  $("serial-info").addEventListener("click", () => serialSend("INFO"));
  $("serial-rns").addEventListener("click", () => serialSend("RNS"));
  $("serial-config").addEventListener("click", () => serialSend("CONFIG"));
  $("serial-form").addEventListener("submit", (e) => {
    e.preventDefault();
    const input = $("serial-command");
    const line = input.value.trim();
    if (line) serialSend(line);
    input.value = "";
  });
  serialButtons();
}

// ---------------------------------------------------------------- start
wireFlow();
wireSerial();
$("write-eraser").addEventListener("click", (e) => writeToDrive("eraser", e.currentTarget, $("status-eraser")));
$("write-firmware").addEventListener("click", (e) => writeToDrive("firmware", e.currentTarget, $("status-firmware")));
if (!("showDirectoryPicker" in window)) {
  for (const id of ["status-eraser", "status-firmware"])
    status($(id), "busy", "Write to the node needs Chrome or Edge on a computer; Download and copy works here.");
}
render();
loadManifest();
