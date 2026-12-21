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
| v1.0.0 | `fedc931bea0b1cd5d1d0546d67566da76d3f4a64246b69a8520d02b7beb87145` | `46928e839e044b6d1fbea596f26973e62cc5a3a54e4c164ae24e51715a5786cb` |

## Reporting a problem

For ordinary problems start a thread in **Discussions**. For something sensitive (for example a vulnerability), use GitHub's private *Report a vulnerability* button on the repository's Security tab instead of posting it publicly.
