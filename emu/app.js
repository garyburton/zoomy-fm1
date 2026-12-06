// made by tools/build.py: the emulator's parts (fm1.toml emu) and the app's own part of the page
import { compose } from "./parts/parts.js";
import * as midi from "./parts/midi.js";
import * as port from "./parts/port.js";
import * as data from "./parts/data.js";
import * as image from "./parts/image.js";
import * as own from "./app_own.js";
export const { attach, message } = compose({ midi, port, data, image }, own, { id: "zoomy", name: "ZOOMY", backupExt: "bak" });
