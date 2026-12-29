{
  description = "Kiriflux – KDE Plasma RSS reader for Miniflux";

  inputs = {
    nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";
    nix2flatpak.url = "github:neobrain/nix2flatpak";
  };

  outputs = { self, nixpkgs, nix2flatpak }:
    let
      system = "x86_64-linux";
      pkgs = nixpkgs.legacyPackages.${system};
      fs = pkgs.lib.fileset;
      appFiles = fs.unions [
        ./CMakeLists.txt
        ./src
        ./icons
        ./org.kde.kiriflux.desktop
      ];
      testFiles = fs.difference (fs.unions [ appFiles ./tests ./.qmllint.ini ]) (fs.maybeMissing ./tests/secrets.h);
    in
    {
      packages.${system} = {
        default = pkgs.stdenv.mkDerivation {
          pname = "kiriflux";
          version = "0.3.0";
          src = fs.toSource {
            root = ./.;
            fileset = appFiles;
          };

          nativeBuildInputs = with pkgs; [
            cmake
            ninja
            kdePackages.wrapQtAppsHook
            kdePackages.extra-cmake-modules
          ];

          buildInputs = (with pkgs.kdePackages; [
            qtbase
            qtdeclarative
            qtsvg
            qtimageformats
            kimageformats
            qtwayland
            kirigami
            qqc2-desktop-style
            qqc2-breeze-style
            sonnet
            syntax-highlighting
            kconfig
            ki18n
            kcoreaddons
            kitemmodels
            kdbusaddons
            qtkeychain
            qtwebengine
            plasma-integration
            breeze
            breeze-icons
          ]) ++ [
            pkgs.lexbor
          ];

          cmakeFlags = [
            "-DBUILD_TESTING=OFF"
            "-DNIX_BUILD=ON"
          ];

          doCheck = false;

          preFixup = ''
            qtWrapperArgs=(
              --unset NIXPKGS_QT6_QML_IMPORT_PATH
              --unset QML2_IMPORT_PATH
              --set QTWEBENGINEPROCESS_PATH "${pkgs.kdePackages.qtwebengine}/libexec/QtWebEngineProcess"
              --set QTWEBENGINE_RESOURCES_PATH "${pkgs.kdePackages.qtwebengine}/resources"
              --set QTWEBENGINE_LOCALES_PATH "${pkgs.kdePackages.qtwebengine}/translations/qtwebengine_locales"
              --prefix XDG_DATA_DIRS : "${pkgs.kdePackages.breeze-icons}/share"
              --set QT_QPA_PLATFORMTHEME "kde"
              --set QT_QUICK_CONTROLS_STYLE "org.kde.desktop"
              "''${qtWrapperArgs[@]}"
            )
          '';
        };

        flatpak = nix2flatpak.lib.${system}.mkFlatpak {
          appId = "org.kde.kiriflux";
          package = self.packages.${system}.default;
          runtime = "org.kde.Platform/6.10";
          permissions = {
            share = [ "ipc" "network" ];
            sockets = [ "x11" "wayland" "pulseaudio" "session-bus" ];
            devices = [ "dri" ];
            filesystems = [
              "xdg-run/dconf"
              "xdg-config/kdeglobals:ro"
            ];
            talk-names = [
              "org.freedesktop.Notifications"
              "org.freedesktop.secrets"
              "org.kde.kwalletd6"
              "org.kde.StatusNotifierWatcher"
              "com.canonical.AppMenu.Registrar"
              "org.kde.kappmenu"
            ];
          };
          skipAbiChecks = true;
        };
      };

      checks.${system}.unit-tests = self.packages.${system}.default.overrideAttrs (_old: {
        pname = "kiriflux-unit-tests";
        src = fs.toSource {
          root = ./.;
          fileset = testFiles;
        };
        cmakeFlags = [
          "-DBUILD_TESTING=ON"
          "-DKIRIFLUX_ENABLE_LIVE_TESTS=OFF"
          "-DNIX_BUILD=ON"
        ];
        doCheck = true;
        dontWrapQtApps = true;
        checkPhase = ''
          runHook preCheck
          export HOME="$TMPDIR"
          export XDG_RUNTIME_DIR="$TMPDIR/runtime"
          mkdir -p "$XDG_RUNTIME_DIR"
          chmod 700 "$XDG_RUNTIME_DIR"
          export QT_QPA_PLATFORM=offscreen
          export QML_DISABLE_DISK_CACHE=1
          ctest --output-on-failure --parallel "$NIX_BUILD_CORES"
          QML_IMPORT_PATHS="${pkgs.lib.makeSearchPath "lib/qt-6/qml" (with pkgs.kdePackages; [
            kirigami.unwrapped
            qqc2-desktop-style
            qqc2-breeze-style
            sonnet
            kitemmodels
            qtdeclarative
            qtwebengine
          ])}"
          IFS=: read -ra _qml_paths <<< "$QML_IMPORT_PATHS"
          _qmllint_args=(-I src)
          for _p in "''${_qml_paths[@]}"; do _qmllint_args+=(-I "$_p"); done
          qmllint "''${_qmllint_args[@]}" ../src/Main.qml ../src/SettingsPage.qml ../src/ui/*.qml
          runHook postCheck
        '';
        installPhase = ''
          touch "$out"
        '';
      });

      devShells.${system}.default = pkgs.mkShell {
        inputsFrom = [ self.packages.${system}.default ];

        packages = with pkgs; [
          gdb
          clang-tools
          gcovr
        ];

        # Mirror the wrapQtAppsHook environment for dev builds
        shellHook = ''
          unset QML2_IMPORT_PATH
          export QML_DISABLE_DISK_CACHE=1
          export CMAKE_GENERATOR=Ninja
          export CMAKE_EXPORT_COMPILE_COMMANDS=ON
          export NIXPKGS_QT6_QML_IMPORT_PATH="${pkgs.lib.makeSearchPath "lib/qt-6/qml" (with pkgs.kdePackages; [
            kirigami.unwrapped
            qqc2-desktop-style
            qqc2-breeze-style
            sonnet
            kitemmodels
            qtdeclarative
            qtwebengine
          ])}"
          export QT_PLUGIN_PATH="${pkgs.lib.makeSearchPath "lib/qt-6/plugins" (with pkgs.kdePackages; [
            qtbase
            qtsvg
            qtimageformats
            kimageformats
            qtwayland
            plasma-integration
            breeze
          ])}"
          export XDG_DATA_DIRS="${pkgs.kdePackages.kirigami}/share:${pkgs.kdePackages.breeze-icons}/share:$XDG_DATA_DIRS"
          export QT_QPA_PLATFORMTHEME="kde"
          export QT_QUICK_CONTROLS_STYLE="org.kde.desktop"
          echo "Kiriflux dev shell ready. Run: cmake -B build -DNIX_BUILD=ON && cmake --build build"
        '';
      };
    };
}
