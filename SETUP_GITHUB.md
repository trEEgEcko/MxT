# Setting up the public repo (step by step)

## 0. What must never go in
Original game files: `.exe`, `.dll`, `.rbh`, `.vmc`, `.pal`, `.sky`, `.dat`, screenshots with game assets,
disassembly listings, lifted/generated source from the exe. `.gitignore`, the pre-commit hook and CI all try to block these,
but the final check is you: look at every file before you push.

## 1. Create the repository
1. Log in at github.com. Tap **+** then **New repository**.
2. Name it, for example `manxtt-port`. Set it to **Public**. Leave "Add README" **unchecked** (we have one).
3. Create it.

## 2A. Push from a computer or Termux (recommended)
```
unzip manxtt-port.zip && cd manxtt-port
git init -b main
sh tools/install_hooks.sh              # installs the pre-commit guard
git add .
git status                             # read the list: no .exe/.dll/data files!
git commit -m "Initial skeleton: tools, docs, CI"
git remote add origin https://github.com/<your-user>/manxtt-port.git
git push -u origin main
```
Use a personal access token as the password when GitHub asks (Settings > Developer settings > Tokens, scope: `repo`).
In Termux: `pkg install git python cmake clang`.

## 2B. Push from the phone browser (no tools)
1. Unzip the file on your phone. Open your new repo on github.com.
2. **Add file > Upload files**, drag the contents (including the hidden `.github`, `.githooks` and `.gitignore` if your file manager shows them).
3. Check the list for game files, then commit. (The pre-commit hook does not run here, so look carefully.)

## 3. Check that CI works
Open the **Actions** tab. The workflow `CI` should go green: it builds the stub, runs the tool self-tests on synthetic files,
and fails if any game file is in the repo. CI never needs your exe.

## 4. Edit LICENSE
Replace `<your name or handle>` in `LICENSE` with your name.

## 5. Day-to-day
```
python3 tools/verify_exe.py /path/to/MANXTT.EXE      # confirm your exe is the supported one
python3 tools/leak_check.py /path/to/MANXTT.EXE -- build/manxtt_host   # before sharing any build
```
Keep the exe, data and any generated output **outside** the repo folder, or in git-ignored `gamedata/` and `generated/`.

## 6. Good habits
- Do not host the exe or data at a public (or "secret") URL for CI to download. Test against your own copy locally, or in a private repo you control.
- Do not upload full-game screenshots or videos to the repo; a few small screenshots in issues are fine.
- If a release APK is made, it must pass `leak_check.py` and must not bundle the exe or data.
