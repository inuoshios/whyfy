cask "whyfy" do
  version "@VERSION@"
  sha256 "@SHA256@"

  url "https://github.com/inuoshios/whyfy/releases/download/v#{version}/Whyfy-#{version}-macos-arm64.dmg"
  name "Whyfy"
  desc "Menu bar Wi-Fi switcher that moves to stronger saved networks"
  homepage "https://github.com/inuoshios/whyfy"

  livecheck do
    url "https://github.com/inuoshios/whyfy/releases/latest"
    strategy :github_latest
  end

  depends_on arch: :arm64
  depends_on macos: :sequoia

  app "Whyfy.app"
  binary "#{appdir}/Whyfy.app/Contents/MacOS/whyfy"

  # Builds are currently signed with a local certificate and are not notarized.
  # Remove the quarantine flag so the first launch works after a brew install.
  postflight_steps do
    system_command "/usr/bin/xattr",
                   args: ["-dr", "com.apple.quarantine", "#{appdir}/Whyfy.app"],
                   sudo: false
  end

  uninstall quit: "com.whyfy.menubar"

  zap trash: [
    "~/.config/whyfy",
    "~/.whyfy.json",
    "~/Library/Application Support/Whyfy",
    "~/Library/Logs/Whyfy",
    "~/Library/Preferences/com.whyfy.menubar.plist",
    "~/Library/Saved Application State/com.whyfy.menubar.savedState",
  ]
end
