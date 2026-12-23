/* The click wheel on the first page. It walks through captured screens of the running
   software: window.WALK = { screen: { t: title, rows: [[picture, label, next screen]] } }. */
(() => {
  const player = document.querySelector('[data-player]');
  if (!player || !window.WALK) return;
  const walk = window.WALK, dir = player.dataset.frames, box = player.querySelector('.screen');
  const wheel = player.querySelector('.wheel'), thumb = player.querySelector('.thumb'), said = player.querySelector('[aria-live]');
  const calm = matchMedia('(prefers-reduced-motion: reduce)'), STEP = 22;   /* degrees of thumb for one line */
  let img = box.querySelector('img'), at = 'main', row = 0, way = [], sound = null, clicks = false;

  const line = () => walk[at].rows[row];
  const tell = () => { said.textContent = `${walk[at].t}: ${line()[1]}`; img.alt = `${walk[at].t}, ${line()[1]} selected`; };
  function tick() {
    if (!clicks) return;
    sound ||= new AudioContext();
    const t = sound.currentTime, o = sound.createOscillator(), g = sound.createGain();
    o.type = 'square'; o.frequency.value = 1900; g.gain.setValueAtTime(.05, t); g.gain.exponentialRampToValueAtTime(.0001, t + .006);
    o.connect(g).connect(sound.destination); o.start(t); o.stop(t + .008);
  }
  function turn(n) {
    const to = Math.max(0, Math.min(walk[at].rows.length - 1, row + n));
    if (to === row) return;
    row = to; img.src = dir + line()[0]; tick(); tell();
  }
  /* Deeper goes left, back goes right, as on the iPod. */
  function slide(sign) {
    const old = img; img = old.cloneNode(); img.src = dir + line()[0]; box.append(img); tell(); tick();
    if (calm.matches) return old.remove();
    const o = { duration: 300, easing: 'cubic-bezier(.77,0,.175,1)', fill: 'both' };
    img.animate([{ transform: `translateX(${100 * sign}%)` }, { transform: 'none' }], o);
    old.animate([{ transform: 'none' }, { transform: `translateX(${-100 * sign}%)` }], o).finished.then(() => old.remove());
  }
  function choose() { const next = line()[2]; if (!next || !walk[next]) return; way.push([at, row]); at = next; row = 0; slide(1); warm(); }
  function back() { if (!way.length) return; [at, row] = way.pop(); slide(-1); }
  function warm() { /* fetch what can come next, so that a line never waits for its picture */
    for (const r of walk[at].rows) { new Image().src = dir + r[0]; if (walk[r[2]]) new Image().src = dir + walk[r[2]].rows[0][0]; }
  }

  let last = null, sum = 0, moved = false;
  const angle = e => { const b = wheel.getBoundingClientRect(); return Math.atan2(e.clientY - b.top - b.height / 2, e.clientX - b.left - b.width / 2) * 180 / Math.PI; };
  wheel.addEventListener('pointerdown', e => { last = angle(e); sum = 0; moved = false; player.classList.remove('hint'); });
  addEventListener('pointermove', e => {
    if (last === null) return;
    const now = angle(e); let d = now - last; if (d > 180) d -= 360; if (d < -180) d += 360;
    last = now; sum += d;
    if (!moved && Math.abs(sum) < 7) return;
    moved = true; player.classList.add('touched'); thumb.style.transform = `rotate(${now + 90}deg)`;
    while (Math.abs(sum) >= STEP) { turn(Math.sign(sum)); sum -= Math.sign(sum) * STEP; }
  });
  const up = () => { last = null; player.classList.remove('touched'); };
  addEventListener('pointerup', up); addEventListener('pointercancel', up);
  wheel.addEventListener('click', e => {
    if (moved) { moved = false; return; }
    const b = e.target.closest('button'); if (!b) return;
    ({ ok: choose, m: back, f: () => turn(1), b: () => turn(-1), p: () => { if (walk.now) { way.push([at, row]); at = 'now'; row = 0; slide(1); } } })[b.dataset.k]();
  });
  player.addEventListener('keydown', e => {
    const k = { ArrowDown: () => turn(1), ArrowRight: () => turn(1), ArrowUp: () => turn(-1), ArrowLeft: () => turn(-1), Escape: back }[e.key];
    if (k) { e.preventDefault(); k(); }
  });
  document.querySelector('.clicker')?.addEventListener('click', e => { clicks = !clicks; e.currentTarget.setAttribute('aria-pressed', clicks); tick(); });
  addEventListener('load', warm); tell();
})();

/* The cable is drawn scene by scene. It begins where the player is plugged in and ends at the plug
   for the computer. Both places depend on the window, so the pieces next to them are moved there.
   Without this script those two joints sit a few pixels apart. */
(function () {
  const joints = [['.player-end', '#body .in', '84.6'], ['.plug', '[data-poster="yellow"] .in', '80.3']].flatMap(([plug, scene, x]) => {
    const end = document.querySelector(plug), box = document.querySelector(scene);
    return end && box ? [...box.querySelectorAll('.cable .w')].map((p) => [end, box, p, p.getAttribute('d'), x]) : [];
  });
  if (!joints.length) return;
  const join = () => joints.forEach(([end, box, p, d, x]) => {
    const a = end.getBoundingClientRect(), b = box.getBoundingClientRect();
    p.setAttribute('d', d.replaceAll(x, ((a.left + a.width / 2 - b.left) / b.width * 100).toFixed(2)));
  });
  join();
  addEventListener('resize', join, { passive: true });
})();
