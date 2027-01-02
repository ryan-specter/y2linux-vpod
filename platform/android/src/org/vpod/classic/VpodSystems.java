package org.vpod.classic;

/**
 * The guest selector model: one "iPod Classic" entry everywhere, with Rockbox
 * and its forks as secondary options. iPod Classic is RepriseOS-powered; the
 * RepriseOS toggle in the app's settings decides whether it boots RepriseOS
 * or the stock firmware. The firmware product stays RepriseOS where it is
 * named as a product (releases, website, docs); the in-emulator option is
 * just iPod Classic. App Store builds offer no toggle and boot the standard
 * way for their flavour.
 */
public final class VpodSystems {
    private VpodSystems() {}

    /** The selector rows, in order: iPod Classic, then the forks. */
    public static final String[] FILES  = { "reprise.bin", "rockbox.bin", "podbox.bin", "rockpod.bin" };
    public static final String[] LABELS = { "iPod Classic", "Rockbox", "PodBox", "RockPod" };

    /** The body iPod Classic boots with the RepriseOS toggle on. */
    public static final String REPRISE_FILE = "reprise.bin";
    /** Older name for the default iPod Classic body (RepriseOS). */
    public static final String DEFAULT_FILE = REPRISE_FILE;
    /** The body iPod Classic boots with the RepriseOS toggle off (stock firmware). */
    public static final String STOCK_FILE = "osos.bin";

    /** The row a stored choice means. Older builds stored the stock firmware
     * as its own row; that choice now folds into iPod Classic. */
    public static String canonicalFile(String stored) {
        if (stored == null || STOCK_FILE.equals(stored)) return REPRISE_FILE;
        return stored;
    }

    /** True when the stored choice says the RepriseOS toggle starts off. */
    public static boolean startsStockFirmware(String stored) {
        return STOCK_FILE.equals(stored);
    }

    /** The menu label for a selector row. */
    public static String labelFor(String file) {
        for (int i = 0; i < FILES.length; i++) {
            if (FILES[i].equals(file)) return LABELS[i];
        }
        return LABELS[0];
    }

    /** The body file iPod Classic boots: the RepriseOS toggle swaps the
     * RepriseOS body for the stock firmware. Other rows always boot their
     * own body. */
    public static String bodyFile(String stored, boolean repriseos) {
        String file = canonicalFile(stored);
        return REPRISE_FILE.equals(file) && !repriseos ? STOCK_FILE : file;
    }

    /** The marker asset build.sh packs into store-flavour APKs
     * (VPOD_STORE_BUILD=1). Store builds offer no RepriseOS toggle. */
    public static final String STORE_FLAVOUR_MARKER = "store.flavour";

    /** The store-safe label for the unlockable guest: never "iPod Classic". */
    public static final String STORE_REPRISE_LABEL = "RepriseOS";
    /** The body a store build boots by default (docs/BUNDLING.md). */
    public static final String STORE_DEFAULT_FILE = "rockbox.bin";

    /** The marker asset build.sh packs into vPod Play APKs (VPOD_PLAY=1). */
    public static final String PLAY_FLAVOUR_MARKER = "play.flavour";

    /** True when the APK's bundled asset list says store flavour. */
    public static boolean storeFlavour(java.util.List<String> bundledAssets) {
        return bundledAssets != null && bundledAssets.contains(STORE_FLAVOUR_MARKER);
    }

    /** True when the APK's bundled asset list says vPod Play flavour. */
    public static boolean playFlavour(java.util.List<String> bundledAssets) {
        return bundledAssets != null && bundledAssets.contains(PLAY_FLAVOUR_MARKER);
    }

    /** True when the Controls menu offers the vPod Play shelf. vPod Play is
     * its own APK (the play flavour): the regular vPod app has no Play menu
     * item or mode; its games live under Get More. */
    public static boolean playShelfOffered(boolean play) {
        return play;
    }

    /** The guest a build starts on: Rockbox in a plain store build, RepriseOS
     * everywhere else (self-installed and vPod Play, store Play included). */
    public static String defaultFile(boolean store) {
        return defaultFile(store, false);
    }

    /** The guest a build starts on, with the vPod Play flavour: Play store
     * boots the bundled RepriseOS payload (docs/BUNDLING.md store-play). */
    public static String defaultFile(boolean store, boolean play) {
        return (play || !store) ? REPRISE_FILE : STORE_DEFAULT_FILE;
    }

    /** True when a store build must wait for the user's own reprise.bin: plain
     * store yes; vPod Play store boots the bundled RepriseOS payload. */
    public static boolean storeImportRequired(boolean store, boolean play) {
        return store && !play;
    }

    /** The user-facing row label: a store build calls the Classic guest
     * "RepriseOS" and lists it only once the user imported reprise.bin. */
    public static String labelFor(String file, boolean store) {
        if (store && REPRISE_FILE.equals(canonicalFile(file))) return STORE_REPRISE_LABEL;
        return labelFor(file);
    }
}
