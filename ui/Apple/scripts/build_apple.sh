#!/usr/bin/env bash
set -euo pipefail

export PATH="/opt/homebrew/bin:/usr/local/bin:$PATH"
ROOT_DIR="$(cd "$(dirname "$0")/../../.." && pwd)"
APPLE_DIR="$ROOT_DIR/ui/Apple"

echo "=== BurnMail Apple Multiplatform Build ==="
echo "ROOT_DIR: $ROOT_DIR"

# 1. Prepare icons from existing 1024px Sonoma & Liquid Glass brand renders
SONOMA_SRC="$ROOT_DIR/ui/ComposeMultiplatform/iosApp/BurnMailiOS/Assets.xcassets/AppIcon.appiconset/AppIcon-1024.png"
GLASS_SRC="$ROOT_DIR/ui/ComposeMultiplatform/iosApp/BurnMailiOS/Assets.xcassets/AppIcon.appiconset/AppIcon-LiquidGlass-1024.png"

ASSETS_DIR="$APPLE_DIR/Resources/Assets.xcassets"
cp "$SONOMA_SRC" "$ASSETS_DIR/AppIcon.appiconset/AppIcon-1024.png"
cp "$GLASS_SRC" "$ASSETS_DIR/AppIconLiquidGlass.appiconset/AppIcon-LiquidGlass-1024.png"
cp "$SONOMA_SRC" "$ASSETS_DIR/BurnMailIconSonoma.imageset/BurnMailIconSonoma.png"
cp "$GLASS_SRC" "$ASSETS_DIR/BurnMailIconLiquidGlass.imageset/BurnMailIconLiquidGlass.png"

for sz in 16 32 64 128 256 512; do
  sips -z "$sz" "$sz" "$SONOMA_SRC" --out "$ASSETS_DIR/AppIcon.appiconset/AppIcon-${sz}.png" >/dev/null
done

# Helper: build burnmail_core static + bundle all dependency .a files via libtool
bundle_core() {
  local plat="$1"
  local extra_flags="$2"
  local out_dir="$3"
  mkdir -p "$out_dir"

  echo "=== Building burnmail_core for $plat ($extra_flags) ==="
  cd "$ROOT_DIR"
  # shellcheck disable=SC2086
  xmake f -p "$plat" -a arm64 -m release --shared_core=n --build_tui=n --build_tests=n $extra_flags -y
  xmake build -v burnmail_core

  # Ask xmake for the exact core .a and all package static .a paths
  local libs_file="/tmp/burnmail_libs_${plat}.txt"
  xmake l -c "
    import('core.project.config')
    import('core.project.project')
    config.load()
    local target = project.target('burnmail_core')
    local libs = {target:targetfile()}
    local seen = {}
    for _, pkg in pairs(target:pkgs()) do
      local dirs = pkg:get('linkdirs')
      if type(dirs) == 'string' then dirs = {dirs} end
      if dirs then
        for _, d in ipairs(dirs) do
          for _, f in ipairs(os.files(path.join(d, '*.a'))) do
            if not seen[f] then
              seen[f] = true
              table.insert(libs, f)
            end
          end
        end
      end
    end
    io.writefile('$libs_file', table.concat(libs, '\n'))
  "

  echo "Bundling static archives into $out_dir/libburnmail_core_bundle.a:"
  cat "$libs_file"
  # shellcheck disable=SC2046
  libtool -static -o "$out_dir/libburnmail_core_bundle.a" $(cat "$libs_file")
  ls -lh "$out_dir/libburnmail_core_bundle.a"
}

TARGET_MODE="${1:-all}"

if [[ "$TARGET_MODE" == "all" || "$TARGET_MODE" == "macos" || "$TARGET_MODE" == "core" ]]; then
  bundle_core "macosx" "" "$APPLE_DIR/Frameworks/macos-arm64"
fi

if [[ "$TARGET_MODE" == "all" || "$TARGET_MODE" == "ios" || "$TARGET_MODE" == "core" ]]; then
  bundle_core "iphoneos" "--appledev=simulator --target_minver=17.0" "$APPLE_DIR/Frameworks/ios-arm64-simulator"
fi

echo "=== Generating Xcode project via XcodeGen ==="
cd "$APPLE_DIR"
xcodegen generate

if [[ "$TARGET_MODE" == "all" || "$TARGET_MODE" == "macos" ]]; then
  echo "=== Building BurnMailMac (macOS arm64) ==="
  xcodebuild -project "$APPLE_DIR/BurnMailApple.xcodeproj" \
    -scheme BurnMailMac \
    -configuration Release \
    -sdk macosx \
    -arch arm64 \
    -derivedDataPath "$APPLE_DIR/build/DerivedDataMac" \
    CODE_SIGN_IDENTITY="" CODE_SIGNING_REQUIRED=NO CODE_SIGNING_ALLOWED=NO \
    build
fi

if [[ "$TARGET_MODE" == "all" || "$TARGET_MODE" == "ios" ]]; then
  echo "=== Building BurnMailiOS (iOS Simulator arm64) ==="
  xcodebuild -project "$APPLE_DIR/BurnMailApple.xcodeproj" \
    -scheme BurnMailiOS \
    -configuration Release \
    -sdk iphonesimulator \
    -arch arm64 \
    -derivedDataPath "$APPLE_DIR/build/DerivedDataiOS" \
    CODE_SIGN_IDENTITY="" CODE_SIGNING_REQUIRED=NO CODE_SIGNING_ALLOWED=NO \
    build
fi

echo "=== Build Complete ==="
