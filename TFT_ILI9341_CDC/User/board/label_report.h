#ifndef __LABEL_REPORT_H
#define __LABEL_REPORT_H

#include "ch32v20x.h"

void LABEL_Init(const char *fw_version);
void LABEL_Poll(void);
void LABEL_ReportPrint(const char *title, const char *content);

#endif /* __LABEL_REPORT_H */
