/*
 * AHS-RTOS control terminal - terminal presentation primitives.
 *
 * Pure formatting: banners, numbered section headers, rules and the
 * fixed-width utilization bar used by the report and core-status views.
 * This module contains no engine data and no scheduling logic; every
 * renderer in report.cpp feeds it numbers that were produced by the
 * AHS-RTOS engine and carried by the authoritative Phase 18 document.
 */

#ifndef AHS_CTL_TERMINAL_H_
#define AHS_CTL_TERMINAL_H_

#include <string>

namespace ctl {
namespace term {

// Full-width rule of '=' or '-'.
std::string rule(char fill = '-', int width = 60);

// Numbered report section: rule, title, rule.
std::string section(int number, const std::string& title);

// Wide banner used at the top of the master demonstration.
std::string banner(const std::string& title);

// Fixed-width 16-cell utilization bar: |██████████░░░░░░|.
std::string bar16(double fraction);

}  // namespace term
}  // namespace ctl

#endif  // AHS_CTL_TERMINAL_H_