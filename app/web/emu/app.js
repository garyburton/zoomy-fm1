// SPDX-License-Identifier: MPL-2.0
// Copyright (C) 2026 the Zoomy FM-1 contributors
// Zoomy's own part of the emulator page: "Load samples..." and
// "Unload samples" buttons in the page bar.
//
// The emulator's data area is the same flash the app reads on a real
// FM-1 (header sector 0x97000, bundle at 0x98000 - see app_file_* in
// app.c). Loading writes a ZYS2 bundle (tools/pack_samples.py) and
// its header into a copy of the kept data area (the data part's
// keep(), fm1.toml emu = ["data"]) and reloads: at boot the app
// attaches the bundle exactly as on hardware, and the data part
// keeps it across reloads. (The site's companion page reaches this
// emulator too, through the port part, and writes the same file
// over the companion protocol; this button is the one-tab path.)
//
// The data part is imported lazily, on click: an emulator build
// without it (FM1B_EMU) must not break the page.

const APP_ID = "zoomy"; // fm1.toml name, lower-case: the data part's id
const HDR_OFF = 0x97000, DATA_OFF = 0x98000, CAP = 278528;
const MAGIC = 0x5A595332; // "ZYS2"

function crc32(bytes) {
  let crc = 0xFFFFFFFF;
  for (let i = 0; i < bytes.length; i++) {
    crc ^= bytes[i];
    for (let k = 0; k < 8; k++) crc = (crc >>> 1) ^ (0xEDB88320 & -(crc & 1));
  }
  return (crc ^ 0xFFFFFFFF) >>> 0;
}

async function dataApi(ctx) {
  try {
    return await import("./parts/data.js");
  } catch {
    ctx.status("This emulator build has no data part (fm1.toml emu = [\"data\"]).");
    return null;
  }
}

async function inject(ctx, bundle) {
  const api = await dataApi(ctx);
  if (!api) return;
  const cur = await api.current();
  if (!cur) throw new Error("the emulator is not running yet - try again in a moment");
  const buf = new Uint8Array(cur.data.slice(0));
  const dv = new DataView(buf.buffer);
  const ho = HDR_OFF - cur.base, doff = DATA_OFF - cur.base;
  if (bundle) {
    if (bundle.length > CAP)
      throw new Error(`that bundle is ${bundle.length} bytes; the samples area holds ${CAP}`);
    if (doff + bundle.length > buf.length)
      throw new Error("the bundle does not fit the emulator's data area");
    dv.setUint32(ho, MAGIC, true);
    dv.setUint32(ho + 4, bundle.length, true);
    dv.setUint32(ho + 8, crc32(bundle), true);
    dv.setUint32(ho + 12, 1, true);
    dv.setUint32(ho + 16, (~MAGIC) >>> 0, true);
    buf.set(bundle, doff);
  } else {
    dv.setUint32(ho, 0, true); // unload: no valid header, synth default
  }
  await api.keep(APP_ID, buf.buffer);
  ctx.status(bundle ? "Samples loaded - restarting the emulator" : "Samples unloaded - restarting");
  location.reload();
}

export function attach(ctx) {
  const bar = document.querySelector(".bar");
  if (!bar) return;
  const load = document.createElement("button");
  load.textContent = "Load samples…";
  const unload = document.createElement("button");
  unload.textContent = "Unload samples";
  const pick = document.createElement("input");
  pick.type = "file";
  pick.accept = ".bin";
  pick.style.display = "none";
  load.onclick = () => pick.click();
  unload.onclick = async () => {
    try { await inject(ctx, null); }
    catch (e) { ctx.status("Unload failed: " + (e && e.message || e)); }
  };
  pick.onchange = async () => {
    const file = pick.files[0];
    pick.value = "";
    if (!file) return;
    try { await inject(ctx, new Uint8Array(await file.arrayBuffer())); }
    catch (e) { ctx.status("Load failed: " + (e && e.message || e)); }
  };
  bar.append(load, unload, pick);
}
