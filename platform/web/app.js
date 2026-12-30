/* vPod Web page controller: feeds the classic shell, starts the wasm worker
 * and sends iPod button presses as GNU/Linux-style guest keys when wired. */
const $ = (id) => document.getElementById(id);
const logEl = $("log");
const firmwareFile = $("firmwareFile");
const diskFile = $("diskFile");
const bootBtn = $("bootBtn");
let firmware = null;
let disk = null;
let worker = null;

function log(line) {
  const span = document.createElement("div");
  span.textContent = line;
  logEl.appendChild(span);
  logEl.scrollTop = logEl.scrollHeight;
}

function renderIdle(text) {
  const canvas = $("screen");
  const ctx = canvas.getContext("2d");
  ctx.fillStyle = "#000";
  ctx.fillRect(0, 0, canvas.width, canvas.height);
  if (text) {
    ctx.fillStyle = "#c7c7cc";
    ctx.font = "600 13px -apple-system, system-ui, sans-serif";
    ctx.textAlign = "center";
    ctx.fillText(text, canvas.width / 2, canvas.height / 2);
  }
}

firmwareFile.addEventListener("change", async () => {
  const file = firmwareFile.files[0];
  firmware = file ? new Uint8Array(await file.arrayBuffer()) : null;
  bootBtn.disabled = !firmware;
  $("hint").textContent = firmware
    ? `Firmware: ${file.name} (${(firmware.length / 1048576).toFixed(1)} MB)`
    : "Load osos.bin (unencrypted 2.0.5 firmware) and boot.";
});

diskFile.addEventListener("change", async () => {
  const file = diskFile.files[0];
  disk = file ? new Uint8Array(await file.arrayBuffer()) : null;
  if (disk) log(`Disk image: ${file.name} (${(disk.length / 1048576).toFixed(1)} MB)`);
});

bootBtn.addEventListener("click", () => {
  if (!firmware) return;
  if (worker) worker.terminate();
  logEl.textContent = "";
  const mode = document.querySelector('input[name="mode"]:checked').value;
  log(`Starting ${mode === "accurate" ? "Accurate (interpreter)" : "Performance (interpreter on WebAssembly)"}`);
  renderIdle("Booting…");
  worker = new Worker("worker.js");
  worker.onmessage = (event) => {
    const { type, text } = event.data || {};
    if (type === "stdout" || type === "stderr") log(text);
    if (type === "status") log(text);
  };
  worker.onerror = (err) => log(`Worker error: ${err.message}`);
  worker.postMessage({ type: "boot", firmware: firmware.buffer, disk: disk ? disk.buffer : null });
});

document.querySelectorAll("#wheel .sector, #select").forEach((btn) => {
  btn.addEventListener("pointerdown", (event) => {
    event.preventDefault();
    btn.classList.add("pressed");
    if (worker) worker.postMessage({ type: "input", key: btn.dataset.key || "Select" });
  });
  const release = () => btn.classList.remove("pressed");
  btn.addEventListener("pointerup", release);
  btn.addEventListener("pointercancel", release);
  btn.addEventListener("pointerleave", release);
});

renderIdle("Powered off");
