#pragma once

#include <QtCore/qglobal.h>

#if defined(PROTEST_CORE_LIBRARY)
#  define PROTEST_CORE_EXPORT Q_DECL_EXPORT
#else
#  define PROTEST_CORE_EXPORT Q_DECL_IMPORT
#endif