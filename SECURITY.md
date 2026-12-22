# Security

## Supported versions

Only the **latest release** of RocketSwap gets security fixes. If you're on an older version, update first and check the problem still happens.

## Reporting a problem

**Don't open a public issue.** Report it privately:

- message a maintainer on [Discord](https://discord.gg/Gfdvwjdwz4), or
- once the repository is public, use GitHub's **Report a vulnerability** button on the **Security** tab.

Please include:

- what the problem is and what an attacker could do with it;
- the steps to reproduce it, ideally the smallest example that shows it;
- the RocketSwap version (bottom of the sidebar) and your Windows version.

**Don't attach** Rocket League game files, package keys, save files, or logs and screenshots that show your Windows username, Epic or Steam ID, or Discord ID.

We'll confirm we got your report and keep you updated. If you'd like, you'll be credited in the fix.

## What counts

RocketSwap runs on your PC with your user's rights and changes game files and the game's network traffic on that PC. These are security problems:

- **Updates:** RocketSwap or its installer accepting an update package that isn't signed with the RocketSwap release key (`rocketswap.zip.sig`), or the signature check being bypassed.
- **Game keys:** RocketSwap accepting a game keys file from `data.rocketswap.dev` that isn't correctly signed, or one with an older version than the keys it already has.
- **Local proxies and certificates:** the name spoofing proxy or the title proxy:
  - decrypting traffic for sites other than the ones it needs;
  - being reachable from other computers;
  - installing an unconstrained root certificate (the name spoofing root CA must stay restricted by critical X.509 Name Constraints to `epicgames.com` and `epicgames.dev` with a 90-day lifetime), leaving the Windows proxy setting changed after RocketSwap closes, or failing to remove the root certificate on exit when **Automatic certificate removal** is enabled in Settings (title proxy always removes its 1-day `config.psynet.gg` certificate on exit).
- **Files:** a helper writing, deleting or replacing files outside the Rocket League folder and RocketSwap's own folders.
- **Archives and imports:** a crafted workshop map, texture pack, preset, sound or repair archive that makes RocketSwap write outside its target folder, run code, or crash in a way an attacker controls.
- **Local channels:** another program on the same PC using RocketSwap's local game bridge or helpers to make it do something the user didn't ask for.
- **Privacy:** error reports, logs or the Console showing file paths, account names or IDs that they're meant to leave out.

**Not security problems** (open a normal issue instead):

- the game crashing or a feature not working;
- anything about Epic's or Psyonix's rules, bans or anti-cheat;
- problems that need someone to already control your Windows account.

## No warranty

RocketSwap is licensed under the GNU General Public License v3.0 and comes with **no warranty** (see [LICENSE](LICENSE)). Reports are handled as quickly as the maintainers can, but there's no guaranteed response time.
