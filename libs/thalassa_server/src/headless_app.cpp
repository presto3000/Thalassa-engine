#include "thalassa/server/headless_app.hpp"

// HeadlessApp is header-only for Milestone 0 (see headless_app.hpp). This
// translation unit exists so thalassa_server links as a real static
// library from day one; Milestone 3 will add multi-instance hosting
// (running several SimWorld/HeadlessApp-like objects per process) and
// networking glue here.

namespace thalassa::server {

// Intentionally empty for Milestone 0.

}  // namespace thalassa::server
