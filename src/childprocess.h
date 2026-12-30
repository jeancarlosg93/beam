#pragma once
#include <QProcess>
#include <csignal>
#include <sys/prctl.h>
#include <unistd.h>
// A helper never outlives Beam, however Beam ends. An orphaned player would
// keep the audience's display with nothing left that can control it.
inline void endWithBeam(QProcess &process) {
  process.setChildProcessModifier([beam = ::getpid()] {
    ::prctl(PR_SET_PDEATHSIG, SIGKILL);
    if (::getppid() != beam)
      ::_exit(1); // Beam ended before the line above took effect.
  });
  // With a modifier Qt uses fork(), whose child first waits for a word from
  // Beam. If Beam ended just then, that copy of it would wait forever.
  process.setUnixProcessParameters(QProcess::UnixProcessFlag::UseVFork);
}
