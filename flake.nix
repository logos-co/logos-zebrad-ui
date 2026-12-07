{
  description = "Logos zebrad_ui: run and manage a local Zcash node (Zebra).";

  inputs = {
    logos-module-builder.url = "github:logos-co/logos-module-builder";
    zebrad_module = {
      url = "github:logos-co/logos-zebrad-module";
      inputs.logos-module-builder.follows = "logos-module-builder";
    };
    # contracts/intents.lidl, for the backend's modules().bind_intents(): the
    # file only, so nothing of intents_module is built or bundled.
    logos-intents-module = {
      url = "github:logos-co/logos-intents-module";
      inputs.logos-module-builder.follows = "logos-module-builder";
    };
  };

  outputs = inputs@{ logos-module-builder, logos-intents-module, ... }:
    let
      module = logos-module-builder.lib.mkLogosQmlModule {
        src = ./.;
        configFile = ./metadata.json;
        flakeInputs = inputs;
      };

      # An app whose backend asks for zcash.node.configure through
      # intents_module, for tests/intents.mjs. Not shipped.
      requester = logos-module-builder.lib.mkLogosQmlModule {
        src = ./tests/fixtures/node_configure_requester;
        configFile = ./tests/fixtures/node_configure_requester/metadata.json;
        flakeInputs = { inherit logos-module-builder logos-intents-module; };
      };

      # `nix run .#ui-tests` with the requester installed beside the app.
      withRequester = system: apps:
        let pkgs = logos-module-builder.inputs.nixpkgs.legacyPackages.${system};
        in apps // {
          ui-tests = {
            type = "app";
            program = "${pkgs.writeShellScript "zebrad-ui-tests" ''
              exec ${apps.ui-tests.program} --module ${requester.packages.${system}.install} "$@"
            ''}";
          };
        };

      # zcash.node.configure through intents_module: the backend module takes deliveries
      # (the glue refuses them all when ZebradBackend has no deliver()), and its own
      # metadata.json, which intents_module reads, provides the intent as a hand-off.
      intentProvider = system:
        let
          pkgs = logos-module-builder.inputs.nixpkgs.legacyPackages.${system};
          lm = logos-module-builder.inputs.logos-module.packages.${system}.default;
          app = module.packages.${system}.default;
          ext = if pkgs.stdenv.hostPlatform.isDarwin then "dylib" else "so";
        in pkgs.runCommand "zebrad-ui-intent-provider" { nativeBuildInputs = [ pkgs.jq lm ]; } ''
          set -euo pipefail
          plugin=${app}/lib/zebrad_ui_backend_plugin.${ext}
          methods=$(lm methods "$plugin" --json | jq -c '[.[].name]')
          test "$methods" = '["view_endpoint","deliver"]' \
            || { echo "FAIL: the backend module's methods are $methods"; exit 1; }
          rc=0
          grep -aq "has no QString deliver" "$plugin" || rc=$?
          case $rc in
            0) echo "FAIL: ZebradBackend has no deliver(), so every delivery is refused"; exit 1 ;;
            1) ;;
            *) echo "FAIL: grep failed ($rc)"; exit 1 ;;
          esac
          echo "PASS: the backend module hands deliveries to ZebradBackend::deliver()"
          jq -e '.provides | any(.intent == "zcash.node.configure" and .handoff == true)' \
            ${app}/lib/zebrad_ui_backend/metadata.json > /dev/null \
            || { echo "FAIL: the backend's metadata.json does not provide the hand-off"; exit 1; }
          echo "PASS: the backend's metadata.json provides zcash.node.configure"
          touch $out
        '';

      # tests/backend: ZebradBackend itself against fakes of the SDK the builder generates:
      # deliver(), with intents_module failing or refusing the answer, the unload waiting for the
      # answers and starting nothing new, and the settings reads and the regtest probe.
      backendTests = system:
        let pkgs = logos-module-builder.inputs.nixpkgs.legacyPackages.${system};
        in pkgs.stdenv.mkDerivation {
          name = "zebrad-ui-backend-tests";
          src = ./.;
          nativeBuildInputs = [ pkgs.cmake pkgs.ninja ];
          buildInputs = [ pkgs.qt6.qtbase pkgs.qt6.qtremoteobjects ];
          dontWrapQtApps = true;
          cmakeDir = "../tests/backend";
          doCheck = true;
          checkPhase = "./deliver_test && ./unload_test && ./settings_test";
          installPhase = "touch $out";
        };
    in
    module // {
      apps = builtins.mapAttrs (system: apps:
        if system == "x86_64-windows" || !(apps ? ui-tests) then apps else withRequester system apps)
        module.apps;
      checks = builtins.mapAttrs (system: checks:
        if system == "x86_64-windows" then checks
        else checks // { intent-provider = intentProvider system; backend-tests = backendTests system; })
        module.checks;
    };
}
