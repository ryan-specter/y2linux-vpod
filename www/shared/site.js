(function () {
  var root = document.documentElement;
  root.classList.add("has-js");

  var storageKey = "iridium-www-theme";
  var reduceMotion = window.matchMedia && window.matchMedia("(prefers-reduced-motion: reduce)").matches;

  function applyTheme(theme) {
    var dark = theme === "dark";
    if (dark) {
      root.setAttribute("data-theme", "dark");
    } else {
      root.removeAttribute("data-theme");
    }
    document.querySelectorAll("[data-theme-toggle]").forEach(function (btn) {
      btn.setAttribute("aria-pressed", dark ? "true" : "false");
      btn.textContent = dark ? "Light" : "Dark";
      btn.setAttribute("aria-label", dark ? "Switch to light theme" : "Switch to dark theme");
    });
  }

  var saved = null;
  try {
    saved = window.localStorage.getItem(storageKey);
  } catch (e) {
    saved = null;
  }
  applyTheme(saved === "dark" ? "dark" : "light");

  document.querySelectorAll("[data-theme-toggle]").forEach(function (btn) {
    btn.addEventListener("click", function () {
      var next = root.getAttribute("data-theme") === "dark" ? "light" : "dark";
      applyTheme(next);
      try {
        window.localStorage.setItem(storageKey, next);
      } catch (e) {
        /* storage can be unavailable on file:// */
      }
    });
  });

  var demo = document.querySelector("[data-wheel-demo]");
  if (!demo) return;

  var DEFAULT_MAP = {
    start: "hub",
    screens: {
      hub: {
        rows: [
          { img: "reprise-main.png", label: "RepriseOS main menu", go: "music" },
          { img: "iridium-home.png", label: "Iridium selector", go: "iridium" },
          { img: "reprise-nowplaying.png", label: "RepriseOS Now Playing", go: "music" }
        ]
      },
      music: {
        rows: [{ img: "reprise-nowplaying.png", label: "RepriseOS Now Playing", go: "hub" }]
      },
      iridium: {
        rows: [{ img: "iridium-home.png", label: "Iridium selector", go: "hub" }]
      }
    }
  };

  var img = demo.querySelector("[data-wheel-img]");
  var caption = demo.querySelector("[data-wheel-caption]");
  var wheel = demo.querySelector("[data-wheel]");
  var notch = demo.querySelector("[data-wheel-notch]");
  var center = demo.querySelector("[data-wheel-center]");
  var menu = demo.querySelector("[data-wheel-menu]");
  var selectedEl = demo.querySelector("[data-wheel-selected]");
  var live = demo.querySelector("[data-wheel-live]");
  if (!img || !wheel || !selectedEl) return;

  var base = "assets/wheel/";
  var map = DEFAULT_MAP;
  var screenKey = map.start;
  var index = 0;
  var dragging = false;
  var lastAngle = 0;
  var angle = 0;

  function rows() {
    var screen = map.screens[screenKey] || map.screens[map.start];
    return (screen && screen.rows) || [];
  }

  function show(nextIndex, announce) {
    var list = rows();
    if (!list.length) return;
    var n = list.length;
    index = ((nextIndex % n) + n) % n;
    var row = list[index];
    var src = row.img.indexOf("/") >= 0 || row.img.indexOf("http") === 0 ? row.img : base + row.img;
    img.src = src;
    img.alt = row.label;
    if (caption) caption.textContent = row.label + " (captured frame)";
    selectedEl.textContent = row.label;
    if (announce && live) live.textContent = "Selected " + row.label + ", " + (index + 1) + " of " + n;
  }

  function turn(step) {
    var list = rows();
    if (!list.length) return;
    show(index + step, true);
    angle += step * 24;
    if (notch) notch.style.transform = "rotate(" + angle + "deg)";
  }

  function select() {
    var row = rows()[index];
    if (!row) return;
    if (row.go && map.screens[row.go]) {
      screenKey = row.go;
      index = 0;
      show(0, true);
      if (live) live.textContent = "Opened " + row.label;
    } else if (live) {
      live.textContent = row.label + " stays in view";
    }
  }

  function back() {
    if (screenKey !== map.start) {
      screenKey = map.start;
      index = 0;
      show(0, true);
      if (live) live.textContent = "Back to the start";
    } else {
      show(0, true);
      if (live) live.textContent = "Back at " + rows()[0].label;
    }
  }

  function angleOf(ev) {
    var r = wheel.getBoundingClientRect();
    var x = ev.clientX - (r.left + r.width / 2);
    var y = ev.clientY - (r.top + r.height / 2);
    return Math.atan2(y, x) * 180 / Math.PI;
  }

  function stepFromDelta(delta) {
    if (Math.abs(delta) > 180) delta -= Math.sign(delta) * 360;
    return delta > 0 ? 1 : -1;
  }

  wheel.addEventListener("pointerdown", function (ev) {
    if (ev.target.closest("[data-wheel-center]")) return;
    dragging = true;
    lastAngle = angleOf(ev);
    wheel.classList.add("is-dragging");
    if (wheel.setPointerCapture) wheel.setPointerCapture(ev.pointerId);
  });

  wheel.addEventListener("pointermove", function (ev) {
    if (!dragging) return;
    var next = angleOf(ev);
    var delta = next - lastAngle;
    if (Math.abs(delta) >= 22) {
      turn(stepFromDelta(delta));
      lastAngle = next;
    }
  });

  function endDrag() {
    dragging = false;
    wheel.classList.remove("is-dragging");
  }

  wheel.addEventListener("pointerup", endDrag);
  wheel.addEventListener("pointercancel", endDrag);

  wheel.addEventListener("wheel", function (ev) {
    ev.preventDefault();
    turn(ev.deltaY > 0 ? 1 : -1);
  }, { passive: false });

  wheel.addEventListener("keydown", function (ev) {
    if (ev.key === "ArrowDown" || ev.key === "ArrowRight") {
      ev.preventDefault();
      turn(1);
    } else if (ev.key === "ArrowUp" || ev.key === "ArrowLeft") {
      ev.preventDefault();
      turn(-1);
    } else if (ev.key === "Enter" || ev.key === " ") {
      ev.preventDefault();
      select();
    } else if (ev.key === "Escape") {
      ev.preventDefault();
      back();
    }
  });

  if (center) {
    center.addEventListener("click", function () {
      select();
      wheel.focus();
    });
  }

  if (menu) {
    menu.addEventListener("click", function () {
      back();
      wheel.focus();
    });
  }

  demo.addEventListener("keydown", function (ev) {
    if (ev.key === "Escape" && document.activeElement !== wheel) {
      back();
    }
  });

  show(0, false);

  function loadMap() {
    if (window.location.protocol !== "http:" && window.location.protocol !== "https:") return;
    if (!window.fetch) return;
    fetch("assets/wheel/map.json").then(function (r) {
      return r.ok ? r.json() : null;
    }).then(function (data) {
      if (data && data.screens && data.start && data.screens[data.start]) {
        map = data;
        base = "assets/wheel/";
        screenKey = map.start;
        index = 0;
        show(0, false);
      }
    }).catch(function () {
      /* keep the built-in three-frame map */
    });
  }
  loadMap();

  if (reduceMotion && notch) notch.style.transition = "none";
})();
