/* Which computer or phone is this? The Get it button says what it is for, and points at that build.
   Without this script, or on a platform with no build of its own, the button says Get it and leads to the preview release. */
(() => {
  const NAMES = { macos: 'macOS', windows: 'Windows', linux: 'Linux', android: 'Android', ios: 'iOS' };
  const ua = navigator.userAgent || '';
  const plat = (navigator.userAgentData && navigator.userAgentData.platform) || navigator.platform || '';
  const touch = (navigator.maxTouchPoints || 0) > 1;
  let key = '';
  if (/Windows Phone/i.test(ua)) key = '';
  else if (/Android/i.test(ua)) key = 'android';
  else if (/iPhone|iPad|iPod/i.test(ua) || (/Mac/i.test(plat) && touch)) key = 'ios';
  else if (/CrOS/i.test(ua) || /CrOS/i.test(plat)) key = '';
  else if (/Mac/i.test(plat) || /Mac OS X/i.test(ua)) key = 'macos';
  else if (/Win/i.test(plat) || /Windows/i.test(ua)) key = 'windows';
  else if (/Linux|X11/i.test(plat) || /Linux|X11/i.test(ua)) key = 'linux';
  if (!key) return;
  for (const a of document.querySelectorAll('[data-get]')) {
    const href = a.getAttribute('data-' + key);
    if (!href) continue;
    a.href = href;
    a.textContent = 'Get it for ' + NAMES[key];
  }
})();
