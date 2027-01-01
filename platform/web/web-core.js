/* vPod web: pure helpers shared by the page and its Node checks. */
(function (root) {
  'use strict';

  /* Read one string value out of an XML plist without needing a DOM. */
  function matchPlistKey(text, key) {
    if (!text) return '';
    const re = new RegExp('<key>' + key + '</key>\\s*<(?:string|integer|real)>([^<]*)</', 'i');
    const m = String(text).match(re);
    return m ? m[1].replace(/&amp;/g, '&').replace(/&lt;/g, '<').replace(/&gt;/g, '>')
      .replace(/&quot;/g, '"').replace(/&apos;/g, "'").trim() : '';
  }

  /* Reject absolute paths, drive letters and parent escapes in a zip entry. */
  function safeZipPath(name) {
    const normalized = String(name || '').replace(/\\/g, '/');
    if (!normalized || normalized.startsWith('/') || /^[A-Za-z]:/.test(normalized)) {
      throw new Error('Unsafe path in package: ' + name);
    }
    const parts = normalized.split('/').filter((p) => p && p !== '.');
    if (parts.some((p) => p === '..')) throw new Error('Unsafe path in package: ' + name);
    return parts.join('/');
  }

  /* Parse the MP4 atoms in an iTunesMetaData file. Only UTF-8 text fields
   * are returned; binary fields (cover art, ids) are skipped. */
  function parseITunesMetaData(bytes) {
    const data = bytes instanceof Uint8Array ? bytes : new Uint8Array(bytes || []);
    const view = new DataView(data.buffer, data.byteOffset, data.byteLength);
    function* atoms(start, end) {
      let at = start;
      while (at + 8 <= end) {
        const size = view.getUint32(at, false);
        if (size < 8 || at + size > end) return;
        const kind = String.fromCharCode(data[at + 4], data[at + 5], data[at + 6], data[at + 7]);
        yield [kind, at + 8, at + size];
        at += size;
      }
    }
    const raw = {};
    for (const [kind, a, b] of atoms(0, data.length)) {
      if (kind !== 'meta') continue;
      for (const [kind2, a2, b2] of atoms(a + 4, b)) {
        if (kind2 !== 'ilst') continue;
        for (const [key, a3, b3] of atoms(a2, b2)) {
          for (const [kind3, a4, b4] of atoms(a3, b3)) {
            if (kind3 !== 'data' || b4 - a4 < 8) continue;
            const type = view.getUint32(a4, false) & 0xffffff;
            if (type !== 1) continue;
            raw[key] = new TextDecoder('utf-8').decode(data.subarray(a4 + 8, b4));
          }
        }
      }
    }
    const first = (...keys) => keys.map((k) => raw[k]).find((v) => v && v.trim()) || '';
    return {
      raw,
      name: first('\u00a9nam', 'name'),
      publisher: first('aART', '\u00a9ART', 'publisher'),
      developer: first('apID', 'developer', 'aART'),
      released: first('\u00a9day', 'released').slice(0, 10),
      description: first('desc', '\u00a9cmt', 'description'),
      genre: first('\u00a9gen', 'genre'),
    };
  }

  /* The latest release from the RepriseOS project. Its core extension set is
   * repriseos-classic.zip + SHA256SUMS; a future release may also publish a
   * device body as reprise.bin (the current v0.5.5 release does not). */
  function pickRepriseUpdate(release) {
    const assets = Array.isArray(release && release.assets) ? release.assets : [];
    const byName = {};
    for (const a of assets) if (a && a.name && a.browser_download_url) byName[a.name] = a.browser_download_url;
    const body = byName['reprise.bin'] || byName['repriseos.bin'] || byName['reprise-os.bin'] || '';
    if (!byName['repriseos-classic.zip']) {
      throw new Error('The latest RepriseOS release has no repriseos-classic.zip asset.');
    }
    return {
      tag: String((release && release.tag_name) || 'latest'),
      bundleUrl: byName['repriseos-classic.zip'],
      sumsUrl: byName['SHA256SUMS'] || '',
      bodyUrl: body,
      assets: byName,
    };
  }

  /* Resolve the core extension ids in a RepriseOS classic bundle manifest. */
  function releaseExtensions(manifestText, sumsText, excludedIds) {
    const manifest = JSON.parse(manifestText);
    const files = (manifest.components && manifest.components.extensions &&
      manifest.components.extensions.files) || {};
    const excluded = new Set((excludedIds || []).map((x) => String(x).toLowerCase()));
    const sums = {};
    for (const line of String(sumsText || '').split(/\r?\n/)) {
      const parts = line.trim().split(/\s+/);
      if (parts.length === 2 && /^[0-9a-f]{64}$/i.test(parts[0])) sums[parts[1]] = parts[0].toLowerCase();
    }
    const out = [];
    for (const [key, sha] of Object.entries(files)) {
      const id = String(key).replace(/_/g, '-');
      if (excluded.has(id.toLowerCase())) continue;
      const digest = String(sha).toLowerCase();
      if (!/^[0-9a-f]{64}$/.test(digest)) throw new Error('Bad extension digest for ' + id);
      if (sums[digest + '.blob'] && sums[digest + '.blob'] !== digest) {
        throw new Error('SHA256SUMS disagrees for ' + id);
      }
      out.push({ id, sha: digest, blob: digest + '.blob' });
    }
    return { manifest, extensions: out };
  }

  /* Pick the newest non-prerelease package from a vPod own-catalog entry. */
  function pickOwnExtension(entry, baseUrl) {
    if (!entry || !entry.id) return null;
    const releases = Array.isArray(entry.releases) ? entry.releases : [];
    const rel = releases.find((r) => r && r.prerelease === false) || releases[0] || null;
    const pkg = rel && rel.package != null ? rel.package : (entry.package != null ? entry.package : null);
    let url = '', sha256 = '', size = 0;
    if (typeof pkg === 'string') url = pkg;
    else if (pkg && typeof pkg === 'object') {
      url = pkg.url || pkg.download || '';
      sha256 = String(pkg.sha256 || pkg.sha || '').toLowerCase();
      size = Number(pkg.size || pkg.bytes || 0);
    }
    if (!url && entry.url) url = entry.url;
    if (!url) return null;
    if (baseUrl && !/^https?:\/\//i.test(url)) {
      url = String(baseUrl).replace(/\/$/, '') + '/' + url.replace(/^\//, '');
    }
    return {
      id: String(entry.id),
      name: String(entry.name || entry.id),
      version: String((rel && rel.version) || entry.version || ''),
      description: String((rel && rel.changelog) || entry.description || ''),
      url,
      sha256,
      size,
    };
  }

  /* Normalize the built-in catalog file, old (array) or new (object). */
  function normalizeCatalog(raw) {
    const games = Array.isArray(raw) ? raw : (Array.isArray(raw && raw.games) ? raw.games : []);
    const packages = Array.isArray(raw && raw.packages) ? raw.packages : [];
    const metadata = (raw && raw.metadata && typeof raw.metadata === 'object') ? raw.metadata : {};
    const byId = {};
    for (const [id, meta] of Object.entries(metadata)) byId[String(id).toLowerCase()] = meta;
    for (const game of games) {
      if (!game || !game.id) continue;
      const id = String(game.id).toLowerCase();
      byId[id] = Object.assign({}, byId[id] || {}, game);
    }
    return { games, packages, metadata, byId };
  }

  function hex(bytes) {
    return Array.from(bytes, (b) => b.toString(16).padStart(2, '0')).join('');
  }

  async function sha256Hex(bytes) {
    const data = bytes instanceof Uint8Array ? bytes : new Uint8Array(bytes || []);
    const subtle = root.crypto && root.crypto.subtle;
    if (subtle) return hex(new Uint8Array(await subtle.digest('SHA-256', data)));
    return '';
  }

  function fmtSize(bytes) {
    const n = Number(bytes) || 0;
    if (n >= 1048576) return (n / 1048576).toFixed(0) + ' MB';
    if (n >= 1024) return (n / 1024).toFixed(0) + ' KB';
    return n + ' B';
  }

  /* Apply a release's classic7g-file-v2 OS recipe to Apple's 2.0.5 osos.bin.
   * The release carries the recipe and its literal data as content-addressed
   * blobs; every input fingerprint, preimage check and the output digest are
   * verified before the body is returned. */
  async function applyOsosRecipe(recipeBytes, dataBytes, ososBytes) {
    const decoder = new TextDecoder('utf-8');
    let recipe;
    try {
      recipe = JSON.parse(decoder.decode(recipeBytes));
    } catch {
      throw new Error('release OS recipe is not valid JSON');
    }
    if (recipe.schema !== 2 || recipe.interface !== 'classic7g-file-v2') {
      throw new Error('release OS recipe is not classic7g-file-v2 schema 2');
    }
    const digest = async (bytes) => {
      const value = await sha256Hex(bytes);
      if (!value) throw new Error('SHA-256 is unavailable in this browser');
      return value;
    };
    const osos = ososBytes instanceof Uint8Array ? ososBytes : new Uint8Array(ososBytes || []);
    const data = dataBytes instanceof Uint8Array ? dataBytes : new Uint8Array(dataBytes || []);
    const declared = recipe.inputs || {};
    const names = Object.keys(declared);
    if (names.length !== 1 || names[0] !== 'osos') {
      throw new Error('release OS recipe wants inputs this build lacks: ' + names.join(', '));
    }
    const fp = declared.osos || {};
    if (fp.bytes !== osos.length || fp.sha256 !== await digest(osos)) {
      throw new Error('osos.bin does not match the release OS recipe fingerprint');
    }
    const dataFp = recipe.data || {};
    if (dataFp.bytes !== data.length || dataFp.sha256 !== await digest(data)) {
      throw new Error('release OS recipe data does not match its fingerprint');
    }
    for (const check of recipe.checks || []) {
      if (check.name !== 'osos') continue;
      const offset = Number(check.offset) || 0;
      const expected = (String(check.hex || '').match(/../g) || []).map((h) => parseInt(h, 16));
      for (let i = 0; i < expected.length; i++) {
        if (osos[offset + i] !== expected[i]) throw new Error('release OS recipe preimage check failed');
      }
    }
    if (recipe.relocations && Object.keys(recipe.relocations).length) {
      throw new Error('release OS recipe relocates an input: not supported here');
    }
    if (recipe.ffs_checksums) throw new Error('release OS recipe patches flash checksums: not supported here');
    const parts = [];
    let total = 0;
    for (const segment of recipe.segments || []) {
      const kind = segment.kind;
      const size = Number(segment.bytes) || 0;
      if (size <= 0) throw new Error('release OS recipe holds an empty segment');
      let chunk;
      if (kind === 'zero') {
        chunk = new Uint8Array(size);
      } else if (kind === 'data') {
        const start = Number(segment.offset) || 0;
        if (start + size > data.length) throw new Error('release OS recipe data segment runs past its data file');
        chunk = data.subarray(start, start + size);
      } else if (kind === 'input') {
        if (segment.name !== 'osos') throw new Error('release OS recipe names an input this build lacks');
        const start = Number(segment.offset) || 0;
        if (start + size > osos.length) throw new Error('release OS recipe input segment runs past osos.bin');
        chunk = osos.subarray(start, start + size);
      } else {
        throw new Error('release OS recipe segment kind ' + kind + ' is not supported');
      }
      parts.push(chunk);
      total += chunk.length;
    }
    const output = new Uint8Array(total);
    let at = 0;
    for (const part of parts) { output.set(part, at); at += part.length; }
    const spec = recipe.output || {};
    if (output.length !== Number(spec.bytes)) {
      throw new Error('assembled ' + output.length + ' bytes, recipe says ' + spec.bytes);
    }
    if (spec.sha256 && (await digest(output)) !== spec.sha256) {
      throw new Error('assembled RepriseOS body does not match the recipe output digest');
    }
    if (output.length <= 0x800 || decoder.decode(output.subarray(0, 7)) !== '87021.0') {
      throw new Error('assembled RepriseOS body has no release header');
    }
    return output;
  }

  const core = {
    matchPlistKey, safeZipPath, parseITunesMetaData, pickRepriseUpdate,
    releaseExtensions, pickOwnExtension, normalizeCatalog, sha256Hex, fmtSize,
    applyOsosRecipe,
  };
  if (typeof module !== 'undefined' && module.exports) module.exports = core;
  root.VPODWebCore = core;
})(typeof globalThis !== 'undefined' ? globalThis : this);
