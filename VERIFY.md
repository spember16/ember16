# Checking an EMBER16 download

Every official release comes with two extra files next to the zip:

- `SHA256SUMS`: the SHA-256 checksum of each release file.
- `SHA256SUMS.sig`: a signature over `SHA256SUMS`, made with the EMBER16 release key.

The release key's public half is below and in the source repository (this file). The git tag of each release
(`v1.2.0` and so on) is signed with the same key.

```
EMBER16 release key (ssh-ed25519):
ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIIX51W0ka3qDGxiko0SsrfX364YPbkymMhYyLSMlIAEw
```

## On a Mac or Linux computer (Terminal)

OpenSSH 8.1 or newer is needed (macOS 11 and later have it).

1. Put the zip, `SHA256SUMS` and `SHA256SUMS.sig` in one folder and open Terminal there.
2. Make a file `allowed_signers` with this one line (the key from above):

   ```
   ember16-release ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIIX51W0ka3qDGxiko0SsrfX364YPbkymMhYyLSMlIAEw
   ```

3. Check the signature:

   ```sh
   ssh-keygen -Y verify -f allowed_signers -I ember16-release -n file -s SHA256SUMS.sig < SHA256SUMS
   ```

   It must print `Good "file" signature for ember16-release`.

4. Check the zip against the list:

   ```sh
   shasum -a 256 -c SHA256SUMS          # Mac
   sha256sum -c SHA256SUMS              # Linux
   ```

   It must print `OK` for the zip.

## On Windows

Windows 10 and 11 include OpenSSH: run the same `ssh-keygen -Y verify` line in PowerShell. For the checksum:

```powershell
Get-FileHash .\EMBER16-<version>.zip -Algorithm SHA256
```

and compare the hash with the line for that file in `SHA256SUMS`.

## Checking a release tag (source)

```sh
git config gpg.ssh.allowedSignersFile allowed_signers
git tag -v v<version>
```

It must print `Good "git" signature for ember16-release`.

## If a check fails

Do not use the file. Download it again from https://ember16.com/download/ or the GitHub releases page of
https://github.com/spember16/ember16. A build from anywhere else is not an official EMBER16 build (see
`TRADEMARKS.md`).
