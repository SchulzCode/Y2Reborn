// SPDX-License-Identifier: MIT
// SDKs with phone support already link the QR encoder into every app.
#if !__has_include(<qrcodegen.h>)
#include "vendor/qrcodegen_impl.h"
#else
#include <qrcodegen.h>
#endif
