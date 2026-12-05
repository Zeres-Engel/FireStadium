#include "fs/types.h"

namespace fs {

int severityRank(const std::string& s) {
  if (s == "critical") return 3;
  if (s == "high") return 2;
  if (s == "medium") return 1;
  if (s == "low") return 0;
  return -1;
}

bool validAlertType(const std::string& t) { return t == "fire" || t == "smoke" || t == "flare"; }

}  // namespace fs
