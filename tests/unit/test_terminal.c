#include "terminal/suite.h"
#include "ui/ui.h"
#include <stdio.h>
#include <string.h>

/* command：向测试终端执行一条控制台命令并断言命令格式有效。 */
void command(struct terminal *t, const char *line)
{
	char buffer[512];
	assert(strlen(line) < sizeof(buffer));
	strcpy(buffer, line);
	assert(execute_command(t, buffer));
}

/* main：执行本程序或测试程序的入口流程。 */
int main(void)
{
	test_config();
	test_platform();
	test_ui();
	test_monitor();
	test_modem();
	puts("terminal unit tests passed");
	return 0;
}
