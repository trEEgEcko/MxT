# Releasing

Checklist for the first public release and every release after it.

## Once: signing key

1. Create a release key **on your own machine** and keep it safe. If it is lost, updates can never be installed over existing installs.
   ```
   keytool -genkeypair -v -keystore mxt-release.jks -alias mxt -keyalg RSA -keysize 4096 -validity 10000
   ```
2. Store the key as GitHub **Secrets** (repository > Settings > Secrets and variables > Actions): the keystore as base64 (`MXT_KEYSTORE_BASE64`), `MXT_KEYSTORE_PASSWORD`, `MXT_KEY_ALIAS`, `MXT_KEY_PASSWORD`. Never commit the keystore.
3. Add a signed-release job to the workflow (builds `assembleRelease`, signs, prints the SHA-256 sums). *Not done yet.*

## Every release

- [ ] Bump `versionName` and `versionCode` in `android/app/build.gradle` (currently `0.1` / `1`).
- [ ] Update [CHANGELOG.md](../CHANGELOG.md) and the version string shown in the app.
- [ ] Run the host tests (see [DEVELOPMENT.md](DEVELOPMENT.md)) and one full race on a device with the log checked for `MISMATCH`.
- [ ] Build the signed APK. Name it `MXT-Superbike-<version>.apk`.
- [ ] Record `sha256sum` of the APK and the certificate fingerprint (`apksigner verify --print-certs`); put both in the release text and in [SECURITY.md](../SECURITY.md).
- [ ] Tag (`v1.0.0`), create the GitHub Release, attach the APK, paste the changelog entry.
- [ ] Check the release text says: needs your own copy of the game, no game files included, official downloads only.

## Before the first public release

- [ ] **LICENSE**: it is MIT. Replace the placeholder `<your name or handle>` in the copyright line. (MIT lets anyone fork and re-brand; the NOTICE asks forks to use their own name and icon. Switching to GPLv3 would require forks to stay open source, but would not stop re-branding either.)
- [ ] Confirm you have the right to use the icon and control artwork. The icon artwork seems to show real-world brand logos on the rider's gear; replace them if you plan to publish on a store.
- [ ] Decide about the generated files described in [NOTICE.md](../NOTICE.md).
- [ ] Delete `mxt_trace_on` from your own game folder to see logs the way users will.

## Store notes

*All files access* (`MANAGE_EXTERNAL_STORAGE`) is restricted on Google Play. GitHub Releases and F-Droid have no such rule; F-Droid would also need a reproducible build.
