# Rockstar Games setup

[English](ROCKSTAR_GAMES.md) | [Español](ROCKSTAR_GAMES-es.md)

This guide covers the initial Rockstar Games integration in OrbisDesk beta-3. The current supported path is the Steam version of Grand Theft Auto IV (AppID 12210).

## Before you start

- Sign in to the Steam account that owns GTA IV in OrbisDesk.
- Set GTA IV's launch mode to **Valve Steam (Online)**. Rockstar's Steam entitlement check needs Valve's Steam client online beside the game. Other Steam launch modes do not meet this requirement. OrbisDesk sets this mode for GTA IV when you have not chosen one yourself; a mode you chose stays until you change it.
- Link that same Steam account to the Rockstar Games account you plan to use. Rockstar allows one Rockstar Games account to be linked to a Steam account at a time. If the accounts are already linked, keep that link and use the matching accounts in OrbisDesk.
- If the Steam copy has never been activated with Rockstar, launch it once on a Windows PC from Steam and complete Rockstar's sign-in, email verification and **Play on Steam** step. Rockstar may refuse the title access token until this first activation is complete.

Rockstar's support guide describes the Steam linking flow: [Linking a Steam account to a Rockstar Games account](https://support.rockstargames.com/articles/5WMfPm1EskH6ZSz9I5rF3Jq/linking-a-steam-account-to-a-rockstar-games-account). You can review linked accounts at [Rockstar Games account connections](https://www.rockstargames.com/account/connections). Rockstar says PC Steam account unlink requests go through its support process; do not unlink an account as a troubleshooting step unless you understand the access and progress consequences.

## Sign in on OrbisDesk

1. Open **Accounts → Rockstar Games**.
2. Choose **Sign in**. OrbisDesk shows a QR code and a sign-in address.
3. Open the address on a phone or browser, sign in to the linked Rockstar Games account, and complete any email or two-step verification prompts.
4. Return to OrbisDesk and wait for the account to show as signed in. Use **Refresh** if needed.

OrbisDesk does not ask for the Rockstar password in its UI. The sign-in is saved privately on the console. The Rockstar account screen has a **Sign out** action to remove it.

## Start the Steam game

1. In Big Picture, select GTA IV and choose **Triangle → Launch mode → Valve Steam (Online)**.
2. Confirm that OrbisDesk shows the Steam account signed in and the Rockstar account signed in.
3. Choose **Play**. OrbisDesk prepares the publisher files and starts GTA IV with the Rockstar helper alongside it.

Steam and Rockstar still check the accounts and game entitlement. OrbisDesk does not bypass ownership. The real Rockstar Games Launcher executable does not run in this flow; OrbisDesk uses the Playden helper to provide the publisher session that the game expects. This is an experimental integration, currently limited to the Steam edition of GTA IV; other Rockstar games are not confirmed by this beta.

## If it does not start

- If OrbisDesk says to choose Valve Steam (Online), change GTA IV's launch mode and try again.
- If the account is signed out or expired, sign in or refresh it under **Accounts → Rockstar Games**.
- If Rockstar reports that the Steam account is linked to a different Rockstar account, use the Rockstar account that is linked to the Steam account that owns GTA IV. OrbisDesk cannot change the link.
- If Rockstar refuses the title access token, verify the Steam/Rockstar account link and complete the first Windows launch from Steam described above.
- If setup or launch still fails, keep the OrbisDesk run log and report the exact screen or message. A successful Rockstar sign-in alone does not prove that the game launch or Steam entitlement check succeeded.

## How this relates to Playden

Playden's [0.12 release notes](https://github.com/leolobato/playden-ps5/releases/tag/v0.12.0) describe Rockstar sign-in from a phone/browser and a helper running beside supported games. Its [helper-program issue #160](https://github.com/leolobato/playden-ps5/issues/160) records the background process work. OrbisDesk adapts that approach for its own Big Picture, account storage and launch flow; its initial implementation is tracked in [OrbisDesk PR #391](https://github.com/jl-casella/OrbisDesk/pull/391).
