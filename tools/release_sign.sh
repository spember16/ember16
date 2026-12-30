#!/bin/sh
# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 the EMBER16 authors
# [protect] Sign an EMBER16 release: SHA256SUMS of the release files + its SSH signature, and a signed git tag.
#
#   usage: tools/release_sign.sh VERSION RELEASE_DIR [REPO]
#     VERSION      e.g. 1.2.0 (the tag is v1.2.0)
#     RELEASE_DIR  the folder with the files that go on the download page (EMBER16-1.2.0.zip ...)
#     REPO         the git clone the release was built from (default: ~/code/ember16, the public source); the tag is
#                  made there on HEAD, signed, and NOT pushed
#   env: E16_SIGNING_KEY   private key (default ~/.ssh/ember16_signing; never copied, never printed)
#        E16_VERIFY_MD     the VERIFY.md whose key block must hold this key's public half (default REPO/VERIFY.md)
#        E16_SIGN_TEST=1   dry runs only: accept a VERIFY.md that still has the placeholder (tests use a throwaway key)
#
# Writes RELEASE_DIR/SHA256SUMS and RELEASE_DIR/SHA256SUMS.sig (namespace "file"), checks both the way VERIFY.md tells
# users to, then tags. Refuses when: the key is missing, VERIFY.md does not publish this key, the tag exists, or the
# repo has uncommitted changes. See docs/RELEASE_CHECKLIST.md.
set -e
V=$1; DIR=$2; REPO=${3:-$HOME/code/ember16}
[ -n "$V" ] && [ -d "$DIR" ] || { echo "usage: $0 VERSION RELEASE_DIR [REPO]" >&2; exit 2; }
KEY=${E16_SIGNING_KEY:-$HOME/.ssh/ember16_signing}
PRINCIPAL=ember16-release
[ -f "$KEY" ] && [ -f "$KEY.pub" ] || { echo "no signing key $KEY (+ .pub): run  zsh ~/code/ember16-signature-setup.sh  first" >&2; exit 1; }
[ -d "$REPO/.git" ] || { echo "$REPO is not a git clone" >&2; exit 1; }
VMD=${E16_VERIFY_MD:-$REPO/VERIFY.md}
PUBKEY=$(awk '{print $1" "$2}' "$KEY.pub")
if ! grep -qF "$PUBKEY" "$VMD" 2>/dev/null; then
  if [ "${E16_SIGN_TEST:-0}" = 1 ] && grep -q "<the public key goes here" "$VMD" 2>/dev/null; then
    echo "TEST: $VMD still has the placeholder (E16_SIGN_TEST=1)"
  else
    echo "refused: $VMD does not publish this key. Put this line in its key block first:" >&2
    echo "  $PUBKEY" >&2
    exit 1
  fi
fi
TAG=v$V
git -C "$REPO" rev-parse -q --verify "refs/tags/$TAG" >/dev/null && { echo "refused: tag $TAG exists in $REPO" >&2; exit 1; }
[ -z "$(git -C "$REPO" status --porcelain)" ] || { echo "refused: $REPO has uncommitted changes" >&2; exit 1; }

T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
printf '%s %s\n' "$PRINCIPAL" "$PUBKEY" > "$T/allowed_signers"

# 1. checksums of every release file (not the checksum files themselves), names relative to RELEASE_DIR
( cd "$DIR" && rm -f SHA256SUMS SHA256SUMS.sig && find . -maxdepth 1 -type f ! -name 'SHA256SUMS*' ! -name '.*' \
    | sed 's|^\./||' | LC_ALL=C sort | while IFS= read -r f; do shasum -a 256 "$f"; done > "$T/sums" && mv "$T/sums" SHA256SUMS )
[ -s "$DIR/SHA256SUMS" ] || { echo "no files in $DIR" >&2; exit 1; }
# 2. the signature (ssh-keygen asks for the key's passphrase here)
ssh-keygen -Y sign -f "$KEY" -n file "$DIR/SHA256SUMS"
# 3. check as a user would (VERIFY.md)
ssh-keygen -Y verify -f "$T/allowed_signers" -I "$PRINCIPAL" -n file -s "$DIR/SHA256SUMS.sig" < "$DIR/SHA256SUMS"
( cd "$DIR" && shasum -a 256 -c SHA256SUMS )
# 4. the signed tag on the commit the release was built from
git -C "$REPO" -c gpg.format=ssh -c user.signingkey="$KEY.pub" tag -s "$TAG" -m "EMBER16 $V"
git -C "$REPO" -c gpg.ssh.allowedSignersFile="$T/allowed_signers" tag -v "$TAG"
echo
echo "signed: $DIR/SHA256SUMS(.sig), tag $TAG on $(git -C "$REPO" rev-parse --short HEAD) in $REPO (not pushed)"
echo "next (by hand, as spember16): git -C $REPO push origin $TAG ; upload SHA256SUMS + SHA256SUMS.sig with the zip"
