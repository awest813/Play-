#!/bin/bash
# Runs a program in Play with each renderer, checks its picture, and quits.
# Needs Xvfb, openbox, xdotool, ImageMagick and Mesa's software drivers.
#
# Usage: try_linux_app.sh <program, such as the AppImage>
set -e
APP=$(realpath "$1")
DIR=$(cd "$(dirname "$0")/../.." && pwd)
WORK=$(mktemp -d)
export HOME=$WORK XDG_CONFIG_HOME=$WORK/.config XDG_DATA_HOME=$WORK/.local/share XDG_RUNTIME_DIR=$WORK
export SDL_AUDIO_DRIVER=dummy DISPLAY=:77
unset WAYLAND_DISPLAY
Xvfb $DISPLAY -screen 0 1280x1024x24 +extension GLX > /dev/null 2>&1 &
XVFB=$!
trap 'kill $XVFB; rm -rf "$WORK"' EXIT
sleep 2
openbox > /dev/null 2>&1 &

# try_app <name> <renderer> <has a picture> [environment variables...]
try_app()
{
	local NAME=$1 RENDERER=$2 DRAWS=$3
	shift 3
	echo "== $NAME"
	mkdir -p "$XDG_CONFIG_HOME/Play Data Files"
	# Quitting mustn't ask for a confirmation
	cat > "$XDG_CONFIG_HOME/Play Data Files/config.xml" <<-EOF
	<Config>
		<Preference Name="video.gshandler" Type="integer" Value="$RENDERER"/>
		<Preference Name="ui.showexitconfirmation" Type="boolean" Value="false"/>
	</Config>
	EOF
	env "$@" "$APP" --elf "$DIR/tests/bench/gs_scenes.elf" > "$WORK/log" 2>&1 &
	local PID=$!
	sleep 15
	import -window root "app_$NAME.png"
	if ! kill -0 $PID; then cat "$WORK/log"; echo "Stopped"; return 1; fi
	cat "$WORK/log"
	local WINDOW=$(xdotool search --onlyvisible --name '^Play( |$)' | head -1)
	[ -n "$WINDOW" ] || { echo "No window"; kill $PID; return 1; }
	if [ $DRAWS = 1 ]; then
		convert "app_$NAME.png" -gravity center -crop 400x300+0+0 +repage -type TrueColor "BMP3:$WORK/app.bmp"
		python3 "$DIR/.github/CI_MISC/check_picture.py" "$WORK/app.bmp"
	fi
	xdotool windowactivate --sync $WINDOW key ctrl+q
	timeout 20 tail --pid=$PID -f /dev/null || { echo "Didn't quit"; kill -9 $PID; return 1; }
	wait $PID
}

NO_VULKAN="VK_DRIVER_FILES=/none VK_ICD_FILENAMES=/none"
try_app vulkan 1 1
try_app opengl 1 1 $NO_VULKAN
try_app no_driver 1 0 $NO_VULKAN MESA_GL_VERSION_OVERRIDE=2.1 MESA_GLSL_VERSION_OVERRIDE=120
echo "The app works."
