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
          "-DAUTOIME_DEFAULT_RESOURCES_DIR=${placeholder "out"}/share/auto-input/resources"
          "-DAUTOIME_DEFAULT_RIME_SHARED_DATA_DIR=${pkgs.rime-data}/share/rime-data"
        ];

        meta = with pkgs.lib; {
          description = "AutoInput shared Rime engine owner and deployment CLI";
          platforms = [ "x86_64-linux" ];
        };
      };
    in {
      packages.${system} = {
        inherit autoinput-engine;
        default = autoinput-engine;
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

      checks.${system}.engine-tests = autoinput-engine.overrideAttrs (old: {
        pname = "autoinput-engine-tests";
        doCheck = true;
        nativeBuildInputs = old.nativeBuildInputs ++ [ pkgs.rime-data ];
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
    };
}
