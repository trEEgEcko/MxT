# Releasing

How a release is made: you push a **tag** (for example `v1.0.0`), the `release` workflow builds the **signed** APK, and GitHub publishes a Release with the APK, its SHA-256 and the signing-certificate SHA-256. The workflow is in `.github/workflows/release.yml`; the signing key is never stored in the repository.

## One time: the signing key

If you already have a release keystore, skip step 1 and just add the four secrets. **Never** commit a keystore, and keep a backup somewhere safe (a password manager, an offline drive): if the key is lost, nobody can update over an existing install.

1. Create the key on your own device (Termux: `pkg install openjdk-17`):
   ```
   keytool -genkeypair -v -keystore ~/mxt-release.jks -alias mxt -keyalg RSA -keysize 4096 -validity 10000
   ```
   Choose one strong password (use it for both the store and the key when asked).
2. Turn it into text: `base64 -w0 ~/mxt-release.jks > ~/mxt-release.b64`
3. Add four **repository secrets** (GitHub > Settings > Secrets and variables > Actions), either in the browser or with the GitHub CLI (`pkg install gh`, `gh auth login`, then e.g. `gh secret set MXT_KEYSTORE_BASE64 < ~/mxt-release.b64`):

   | Secret | Value |
   |---|---|
   | `MXT_KEYSTORE_BASE64` | the contents of `mxt-release.b64` |
   | `MXT_KEYSTORE_PASSWORD` | the keystore password |
   | `MXT_KEY_ALIAS` | `mxt` (or the alias you used) |
   | `MXT_KEY_PASSWORD` | the key password |
4. Delete `mxt-release.b64` from the phone once the secret is saved.

## Dry run (recommended before the first tag)

GitHub > Actions > **release** > *Run workflow*. It builds and signs the APK and keeps it as a build artifact (`mxt-release-apk`, with `SHA256SUMS.txt` and the draft release text). Nothing is published. Install it on a phone and play a race.

> A release APK is signed with a different key than the debug APKs from CI. Android will refuse to install it over a debug build ("conflicts with an existing package"): uninstall the debug build first. Your game folder and music are not touched; only the app's settings are lost.

## Publish

1. Make sure `versionName` / `versionCode` in `android/app/build.gradle` and [CHANGELOG.md](../CHANGELOG.md) are right (version 1.0.0 = code 10000: major*10000 + minor*100 + patch).
2. Tag and push: `git tag v1.0.0-rc1` then `git push origin v1.0.0-rc1`. A tag with a dash (`-rc1`, `-beta1`) is published as a **pre-release**; a plain `v1.0.0` is a normal release.
3. When the workflow is green, open the Release, check the text, and copy the two SHA-256 values into the table in [SECURITY.md](../SECURITY.md).

## Checklist before the first public release

- [ ] The four secrets exist and a dry run produced a signed APK that installs and plays.
- [ ] **LICENSE** (MIT): the copyright line has your name or handle, not the placeholder.
- [ ] The icon artwork seems to show real-world brand logos on the rider's gear; replace them if you plan to publish on a store.
- [ ] Decide about the generated files described in [NOTICE.md](../NOTICE.md).
- [ ] Discussions are enabled (Issues are off on purpose).
- [ ] Delete `mxt_trace_on` from your own game folder and check a log the way users will see it.
- [ ] The Release text says: needs your own copy of the game, no game files included, official downloads only.

## Notes

* Release builds do not use R8 (the Java part is tiny and the real logic is native) and do not run lint, so the build does not depend on checks that cannot be tested off-line.
* *All files access* (`MANAGE_EXTERNAL_STORAGE`) is restricted on Google Play. GitHub Releases and F-Droid have no such rule; F-Droid would also need a reproducible build.
