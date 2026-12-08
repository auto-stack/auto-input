{
  description = "AutoInput Linux shared engine and Fcitx 5 frontend (Aunix / COSMIC Wayland)";

  inputs.nixpkgs.url = "https://releases.nixos.org/nixos/26.05/nixos-26.05.12297.cd4ea8d57de1/nixexprs.tar.xz";

  outputs = { self, nixpkgs }:
    let
      system = "x86_64-linux";
      pkgs = nixpkgs.legacyPackages.${system};
      src = pkgs.lib.cleanSourceWith {
        src = ./.;
        filter = path: type:
          let
            rel = pkgs.lib.removePrefix (toString ./. + "/") (toString path);
          in
            !(pkgs.lib.hasPrefix "windows/ime/build" rel) &&
            !(pkgs.lib.hasPrefix "linux/build" rel) &&
            !(pkgs.lib.hasPrefix "shared/resources/build" rel) &&
            !(pkgs.lib.hasPrefix "shared/resources/luna_pinyin.userdb" rel) &&
            !(rel == "shared/resources/default.custom.yaml") &&
            !(rel == "shared/resources/user.yaml") &&
            !(rel == "shared/resources/installation.yaml") &&
            !(pkgs.lib.hasPrefix ".git" rel);
      };
      autoinput-engine = pkgs.stdenv.mkDerivation {
        pname = "autoinput-engine";
        version = "0.3.18";
        inherit src;

        nativeBuildInputs = [
          pkgs.cmake
          pkgs.ninja
          pkgs.pkg-config
        ];
        buildInputs = [
          pkgs.librime
          pkgs.nlohmann_json
        ];

        cmakeDir = "../linux";
        cmakeFlags = [
          "-DAUTOIME_BUILD_FCITX5=OFF"
          "-DAUTOIME_DEFAULT_RESOURCES_DIR=${placeholder "out"}/share/auto-input/resources"
          "-DAUTOIME_DEFAULT_RIME_SHARED_DATA_DIR=${pkgs.rime-data}/share/rime-data"
        ];

        meta = with pkgs.lib; {
          description = "AutoInput shared Rime engine owner and deployment CLI";
          platforms = [ "x86_64-linux" ];
        };
      };

      fcitx5-autoinput = pkgs.stdenv.mkDerivation {
        pname = "fcitx5-autoinput";
        version = "0.3.18";
        inherit src;

        nativeBuildInputs = [
          pkgs.cmake
          pkgs.ninja
          pkgs.pkg-config
        ];
        buildInputs = [
          pkgs.librime
          pkgs.nlohmann_json
          pkgs.fcitx5
        ];

        cmakeDir = "../linux";
        cmakeFlags = [
          "-DAUTOIME_BUILD_FCITX5=ON"
          "-DAUTOIME_DEFAULT_RESOURCES_DIR=${autoinput-engine}/share/auto-input/resources"
          "-DAUTOIME_DEFAULT_RIME_SHARED_DATA_DIR=${pkgs.rime-data}/share/rime-data"
          "-DAUTOIME_DEFAULT_ENGINE_BIN=${autoinput-engine}/bin/autoime-engine"
        ];

        buildFlags = [ "autoinput" ];
        installPhase = ''
          runHook preInstall
          mkdir -p $out/lib/fcitx5 $out/share/fcitx5/addon $out/share/fcitx5/inputmethod \
            $out/share/icons/hicolor/scalable/apps $out/share/icons/hicolor/scalable/status
          cp libautoinput.so $out/lib/fcitx5/
          cp ../linux/fcitx5/autoinput.conf $out/share/fcitx5/addon/autoinput.conf
          cp ../linux/fcitx5/autoinput-im.conf $out/share/fcitx5/inputmethod/autoinput.conf
          cp ../linux/fcitx5/icons/autoinput-zh.svg $out/share/icons/hicolor/scalable/apps/
          cp ../linux/fcitx5/icons/autoinput-en.svg $out/share/icons/hicolor/scalable/apps/
          cp ../linux/fcitx5/icons/autoinput-zh.svg $out/share/icons/hicolor/scalable/status/
          cp ../linux/fcitx5/icons/autoinput-en.svg $out/share/icons/hicolor/scalable/status/
          runHook postInstall
        '';

        meta = with pkgs.lib; {
          description = "AutoInput Fcitx 5 input method addon";
          platforms = [ "x86_64-linux" ];
        };
      };

      autoinput = pkgs.symlinkJoin {
        name = "autoinput-0.3.18";
        paths = [ autoinput-engine fcitx5-autoinput ];
      };

      nixosModule = { lib, ... }: {
        i18n.inputMethod = {
          enable = true;
          type = "fcitx5";
          fcitx5 = {
            waylandFrontend = true;
            addons = [ fcitx5-autoinput ];
            settings.inputMethod = lib.mkDefault {
              "Groups/0" = {
                Name = "Default";
                "Default Layout" = "us";
                DefaultIM = "autoinput";
              };
              "Groups/0/Items/0".Name = "keyboard-us";
              "Groups/0/Items/1".Name = "autoinput";
              GroupOrder."0" = "Default";
            };
          };
        };
        environment.systemPackages = [ autoinput ];
        environment.sessionVariables = {
          AUTOIME_RESOURCES_DIR = "${autoinput-engine}/share/auto-input/resources";
          AUTOIME_RIME_SHARED_DATA_DIR = "${pkgs.rime-data}/share/rime-data";
          AUTOIME_ENGINE_BIN = "${autoinput-engine}/bin/autoime-engine";
        };
      };

      evalCheck = nixpkgs.lib.nixosSystem {
        inherit system;
        modules = [
          nixosModule
          ({ ... }: {
            boot.loader.systemd-boot.enable = true;
            fileSystems."/" = { device = "/dev/sda1"; fsType = "ext4"; };
            system.stateVersion = "26.05";
          })
        ];
      };
    in {
      packages.${system} = {
        inherit autoinput-engine fcitx5-autoinput autoinput;
        default = autoinput;
      };

      nixosModules = {
        autoinput = nixosModule;
        default = nixosModule;
      };

      devShells.${system}.default = pkgs.mkShell {
        nativeBuildInputs = [
          pkgs.cmake
          pkgs.ninja
          pkgs.pkg-config
        ];
        buildInputs = [
          pkgs.librime
          pkgs.rime-data
          pkgs.nlohmann_json
          pkgs.fcitx5
          pkgs.python3
        ];
        AUTOIME_RIME_SHARED_DATA_DIR = "${pkgs.rime-data}/share/rime-data";
      };

      checks.${system} = {
        engine-tests = autoinput-engine.overrideAttrs (old: {
          pname = "autoinput-engine-tests";
          doCheck = true;
          nativeBuildInputs = old.nativeBuildInputs ++ [ pkgs.rime-data ];
          buildInputs = old.buildInputs ++ [ pkgs.fcitx5 ];
          cmakeFlags = [
            "-DAUTOIME_BUILD_FCITX5=ON"
            "-DAUTOIME_DEFAULT_RESOURCES_DIR=${placeholder "out"}/share/auto-input/resources"
            "-DAUTOIME_DEFAULT_RIME_SHARED_DATA_DIR=${pkgs.rime-data}/share/rime-data"
          ];
          checkPhase = ''
            runHook preCheck
            export AUTOIME_RIME_SHARED_DATA_DIR="${pkgs.rime-data}/share/rime-data"
            export HOME="$TMPDIR/home"
            mkdir -p "$HOME"
            ctest --output-on-failure
            runHook postCheck
          '';
          installPhase = ''
            mkdir -p $out
            echo "ok" > $out/result
          '';
        });

        nixos-module-eval = pkgs.runCommand "autoinput-nixos-module-eval" {} ''
          ${if evalCheck.config.i18n.inputMethod.enable
            && evalCheck.config.i18n.inputMethod.type == "fcitx5"
            && evalCheck.config.i18n.inputMethod.fcitx5.waylandFrontend
            then "echo ok > $out"
            else "exit 1"}
        '';
      };
    };
}
