// SPDX-License-Identifier: GPL-3.0-or-later
// Starting an Epic game (stage 3): the arguments Epic's launcher gives a game, so the game's Epic Online Services
// sign in as the player. They carry a one-time exchange code, asked from Epic just before the start and good for a few
// minutes: the game redeems it. It is never written to a log (Wine's logs of a command line hide it too).
#pragma once

#include <atomic>
#include <string>

#include "epic/http.h"
#include "epic_account.h"
#include "epic_install.h"

namespace orbisdesk::epic {

// The argument that holds the exchange code: Wine's logs hide its value (platform/ps4/pw_shell_open.h).
constexpr char kExchangeCodeArgument[] = "-AUTH_PASSWORD=";

// A value as one Windows command-line argument (CommandLineToArgvW's rules): quoted when it has a space, a tab or a
// quote, with quotes and the backslashes before them escaped.
std::string WindowsArgument(const std::string& value);

struct SignInFacts {
  std::string exchange_code, account_id, display_name, locale = "en";
};
// What Epic's launcher adds after the game's own arguments (Legendary and Playden give the same):
// -AUTH_LOGIN=unused -AUTH_PASSWORD=<code> -AUTH_TYPE=exchangecode -epicapp=<app> -epicenv=Prod -EpicPortal
// -epicusername=<name> -epicuserid=<account> -epiclocale=<locale> -epicsandboxid=<namespace>
// [-epicdeploymentid=<deployment>]: Epic Online Services start only with both ids (a Unity game's EOS plugin gives up
// with the sandbox alone: "only one of -epicsandboxid / -epicdeploymentid was given").
std::string SignInArguments(const InstallRecord& record, const SignInFacts& facts);

struct LaunchSignIn {
  enum class Status { kOk, kSignedOut, kNetwork, kRejected, kCanceled };
  Status status = Status::kNetwork;
  std::string arguments;  // kOk: SignInArguments(...); wiped on destruction
  bool learned_deployment = false;  // the record lacked its deployment id and now has it: save the record
  LaunchSignIn() = default;
  LaunchSignIn(const LaunchSignIn&) = default;
  LaunchSignIn& operator=(const LaunchSignIn&) = default;
  ~LaunchSignIn();
};
const char* LaunchSignInName(LaunchSignIn::Status status);

// Asks Epic for an exchange code with the account's access token and returns the sign-in arguments for `record`.
// A record without its deployment id (installed before it was kept) gets it from Epic's manifest location, as the
// install did. `log` gets PWEPIC lines without the code.
LaunchSignIn PrepareSignIn(Account& account, InstallRecord& record, const playden::epic::Transport& transport,
                           const std::atomic<bool>& cancel, const std::function<void(const std::string&)>& log);

}  // namespace orbisdesk::epic
