(function () {
  var root = document.documentElement;
  var storageKey = "iridium-www-theme";

  function applyTheme(theme) {
    if (theme === "dark" || theme === "light") {
      root.setAttribute("data-theme", theme);
    } else {
      root.removeAttribute("data-theme");
    }
    var btn = document.querySelector("[data-theme-toggle]");
    if (btn) {
      var isDark = root.getAttribute("data-theme") === "dark";
      btn.setAttribute("aria-pressed", isDark ? "true" : "false");
      btn.textContent = isDark ? "Light theme" : "Dark theme";
    }
  }

  var saved = null;
  try {
    saved = window.localStorage.getItem(storageKey);
  } catch (e) {
    saved = null;
  }
  if (saved) {
    applyTheme(saved);
  } else if (window.matchMedia && window.matchMedia("(prefers-color-scheme: dark)").matches) {
    applyTheme("dark");
  } else {
    applyTheme("light");
  }

  var themeBtn = document.querySelector("[data-theme-toggle]");
  if (themeBtn) {
    themeBtn.addEventListener("click", function () {
      var next = root.getAttribute("data-theme") === "dark" ? "light" : "dark";
      applyTheme(next);
      try {
        window.localStorage.setItem(storageKey, next);
      } catch (e) {
        /* ignore storage failures */
      }
    });
  }

  var scaleGroups = document.querySelectorAll("[data-scale-controls]");
  scaleGroups.forEach(function (group) {
    var targetId = group.getAttribute("data-target");
    var bezel = targetId ? document.getElementById(targetId) : null;
    if (!bezel) return;
    var buttons = group.querySelectorAll("button[data-scale-value]");
    var caption = bezel.parentElement ? bezel.parentElement.querySelector("[data-scale-caption]") : null;
    buttons.forEach(function (btn) {
      btn.addEventListener("click", function () {
        var val = btn.getAttribute("data-scale-value");
        bezel.setAttribute("data-scale", val);
        buttons.forEach(function (b) {
          b.setAttribute("aria-pressed", b === btn ? "true" : "false");
        });
        if (caption) {
          caption.textContent = val === "240p"
            ? "1:1 native 240p centered inside the 480x360 panel"
            : "Scaled to fill the 480x360 Y2 panel";
        }
      });
    });
  });
})();
