#!/usr/bin/env bash
#
# Packages a runnable Sencha game: the host binary, a game module, cooked
# content, and the shared libraries a clean machine will not have. Two flavours
# come out of the same content -- a dedicated server that runs headless and
# hosts, and a client that joins one -- because that is the pair a session
# needs and building them separately is how they drift apart.
#
# The bundle is self-contained apart from the platform's graphics driver: the
# program, the engine and SDL are in one folder and find each other there, which
# is what makes "copy the directory to the other laptop" work.
#
#   scripts/package_bundle.sh --content <dir> --map <levels/name> --out <dir>
#
# Linux only for now. Windows bundles ride the packaging work in Track F.

set -euo pipefail

REPO_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="$REPO_ROOT/build"
CONTENT_DIR=""
PROGRAM=""
MAP=""
OUT_DIR=""
PORT="27500"
NAME=""

usage()
{
    cat >&2 <<'USAGE'
Usage: package_bundle.sh --content <dir> --map <levels/name> --out <dir> [options]

  --content <dir>   Project content root (the directory holding assets/).
  --map <name>      Level the server hosts, e.g. levels/EntranceHall.
  --out <dir>       Directory to write the bundles into.
  --build <dir>     Build tree of the engine in which the game was built too, as a template in this
                    repository or as its SENCHA_GAME_PROJECT_DIR (default: <repo>/build).
  --program <id>    The id of the game it built, when that is not the project's own.
  --port <n>        UDP port the server binds (default: 27500).
  --name <text>     Bundle name prefix (default: the content directory's name).
USAGE
    exit 2
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --content) CONTENT_DIR="${2:-}"; shift 2 ;;
        --map)     MAP="${2:-}"; shift 2 ;;
        --out)     OUT_DIR="${2:-}"; shift 2 ;;
        --program) PROGRAM="${2:-}"; shift 2 ;;
        --build)   BUILD_DIR="${2:-}"; shift 2 ;;
        --port)    PORT="${2:-}"; shift 2 ;;
        --name)    NAME="${2:-}"; shift 2 ;;
        -h|--help) usage ;;
        *) echo "unknown option: $1" >&2; usage ;;
    esac
done

[[ -n "$CONTENT_DIR" && -n "$MAP" && -n "$OUT_DIR" ]] || usage

CONTENT_DIR="$(cd -- "$CONTENT_DIR" && pwd)"
[[ -d "$CONTENT_DIR/assets" ]] || { echo "no assets/ under '$CONTENT_DIR'" >&2; exit 1; }
[[ -f "$CONTENT_DIR/assets/.cooked/manifest.sidx" ]] || {
    echo "no assets/.cooked/manifest.sidx under '$CONTENT_DIR' -- cook the project first" >&2
    exit 1
}

ENGINE_CONTENT="$BUILD_DIR/share/sencha/engine.spak"
[[ -f "$ENGINE_CONTENT" ]] || { echo "the engine's content not found at '$ENGINE_CONTENT'" >&2; exit 1; }

[[ -n "$NAME" ]] || NAME="$(basename -- "$CONTENT_DIR")"
PLATFORM="$(uname -s | tr '[:upper:]' '[:lower:]')-$(uname -m)"

if [[ -z "$PROGRAM" && -f "$CONTENT_DIR/project.senchaproj" ]]; then
    PROGRAM="$(python3 -c 'import json, sys; print(json.load(open(sys.argv[1])).get("id", ""))' "$CONTENT_DIR/project.senchaproj")"
fi
[[ -n "$PROGRAM" ]] || { echo "the project has no id to find its program by: pass --program" >&2; exit 1; }

mkdir -p "$OUT_DIR"

# What the program runs, wherever it is started from: docs/gameplay/launch.md. A project that states
# no id is left to name itself: a guess would move its players' settings and saves.
write_launch_descriptor()
{
    python3 - "$CONTENT_DIR/project.senchaproj" > "$1" <<'PYTHON'
import json, pathlib, sys
file = pathlib.Path(sys.argv[1])
project = json.loads(file.read_text()) if file.exists() else {}
launch = {"module": "game.so", "content": ["../assets"]}
if "id" in project:
    launch["app"] = {key: project[key] for key in ("id", "name", "version") if key in project}
print(json.dumps(launch, indent=2))
PYTHON
}

write_bundle()
{
    local kind="$1"      # server | client
    local dir="$OUT_DIR/$NAME-$kind-$PLATFORM"

    rm -rf "$dir"
    mkdir -p "$dir/bin" "$dir/licenses"

    cmake --install "$BUILD_DIR" --component "$PROGRAM" --prefix "$dir/bin" > /dev/null
    [[ -x "$dir/bin/$PROGRAM" ]] || { echo "'$BUILD_DIR' built no game with the id '$PROGRAM'" >&2; exit 1; }
    write_launch_descriptor "$dir/bin/launch.json"
    install -m 644 "$ENGINE_CONTENT" "$dir/bin/engine.spak"

    # Content, cooked output included: a bundle that has to be cooked on the
    # target machine is not a bundle.
    # What only the editor reads stays behind: bakes kept for the next cook,
    # unfinished cooks, trashed files and one person's settings.
    tar -C "$CONTENT_DIR" --exclude=.cook-state --exclude=.staging --exclude=.trash --exclude=.lock --exclude='*.user.json' \
        -cf - assets | tar -C "$dir" -xf -

    find "$REPO_ROOT/third_party" -maxdepth 2 -iname "LICENSE*" 2>/dev/null | while read -r license; do
        cp "$license" "$dir/licenses/$(basename -- "$(dirname -- "$license")")-LICENSE.txt" 2>/dev/null || true
    done

    if [[ "$kind" == "server" ]]; then
        cat > "$dir/run-server.sh" <<EOF
#!/usr/bin/env bash
set -euo pipefail
bundle_dir="\$(cd -- "\$(dirname -- "\${BASH_SOURCE[0]}")" && pwd)"

echo "Sencha dedicated server: $MAP on UDP port $PORT"
echo "Give players this machine's address:"
hostname -I 2>/dev/null || true
echo "Type 'quit' or press Ctrl-C to stop."

exec "\$bundle_dir/bin/$PROGRAM" --headless \\
    +map $MAP \\
    +host $PORT
EOF
        chmod +x "$dir/run-server.sh"

        cat > "$dir/README.txt" <<EOF
$NAME dedicated server ($PLATFORM)
$(printf '=%.0s' $(seq 1 $((${#NAME} + 26 + ${#PLATFORM}))))

Runs $MAP and hosts a session on UDP port $PORT. No window and no graphics
driver needed: this process simulates the world and nobody plays in it.

    ./run-server.sh

Stop it by typing 'quit' at its terminal, or with Ctrl-C. Both shut the session
down properly and tell the connected players.

The terminal is also the server's console: type any engine command there, for
example 'net.max_peers 8'.

If a firewall is in the way, allow the port for this boot:

    sudo firewall-cmd --add-port=$PORT/udp

Players run the client bundle and connect to this machine's address. Both ends
must be built from the same source: a mismatch is refused at the handshake
rather than desyncing later.
EOF
    else
        cat > "$dir/run-client.sh" <<EOF
#!/usr/bin/env bash
set -euo pipefail
bundle_dir="\$(cd -- "\$(dirname -- "\${BASH_SOURCE[0]}")" && pwd)"

if (( \$# > 1 )); then
    echo "Usage: \$0 [server-address[:port]]" >&2
    exit 2
fi

server="\${1:-}"
if [[ -z "\$server" ]]; then
    read -r -p "Server address: " server
fi
[[ -n "\$server" ]] || { echo "A server address is required." >&2; exit 2; }
[[ "\$server" == *:* ]] || server="\$server:$PORT"

echo "Connecting to \$server ..."
exec "\$bundle_dir/bin/$PROGRAM" +connect "\$server"
EOF
        chmod +x "$dir/run-client.sh"

        cat > "$dir/README.txt" <<EOF
$NAME client ($PLATFORM)
$(printf '=%.0s' $(seq 1 $((${#NAME} + 10 + ${#PLATFORM}))))

Joins a session hosted by the server bundle. The server tells this process
which world to load, so there is nothing to choose here.

    ./run-client.sh <server-address>

Requires a working Vulkan driver. Both ends must be built from the same source:
a mismatch is refused at the handshake rather than desyncing later.
EOF
    fi

    echo "$dir"
}

server_dir="$(write_bundle server)"
client_dir="$(write_bundle client)"

echo "packaged:"
echo "  $server_dir"
echo "  $client_dir"
