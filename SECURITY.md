# Security and trust

## Official sources

The only official place for downloads is the **Releases** page of this repository: <https://github.com/trEEgEcko/MxT/releases>. Copies on other websites, mirrors or "mod" sites are not ours.

## Verify a download

Each release lists the **SHA-256** of the APK and the **SHA-256 fingerprint of the signing certificate**. Check them before you install:

```
sha256sum MXT-Superbike-<version>.apk
apksigner verify --print-certs MXT-Superbike-<version>.apk
```

A modified or re-signed APK will show a different certificate and will not update an official install.

| Release | APK SHA-256 | Signing certificate SHA-256 |
|---|---|---|
| (first signed release not published yet) | | |

## Reporting a problem

For ordinary problems start a thread in **Discussions**. For something sensitive (for example a vulnerability), use GitHub's private *Report a vulnerability* button on the repository's Security tab instead of posting it publicly.
