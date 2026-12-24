# Iridium ARMv7 Node.js & npm environment (sourced at login and via ENV).
# Caps V8 heap on the 926 MB MT6582 and routes global npm installs to the
# SD card apps volume (/opt/apps) when mounted so internal /data stays free.
export NODE_OPTIONS="${NODE_OPTIONS:-} --max-old-space-size=384"
case ":${PATH}:" in
    *:/usr/local/bin:*) ;;
    *) export PATH="/usr/local/bin:${PATH}" ;;
esac
if [ -d /opt/apps ] && mountpoint -q /opt/apps 2>/dev/null; then
    export NPM_CONFIG_PREFIX=/opt/apps/npm-global
    export npm_config_cache=/opt/apps/npm-cache
    case ":${PATH}:" in
        *:/opt/apps/npm-global/bin:*) ;;
        *) export PATH="/opt/apps/npm-global/bin:${PATH}" ;;
    esac
fi
