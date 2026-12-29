#include <hal/adc.h>
#include <stdio.h>
#include <unistd.h>

static const struct {
	char option;
	enum adc_sensor sensor;
	const char *description;
} sensors[] = {
	{'A', ADC_ALCOHOL,       "alcohol sensor (switch AD1)"},
	{'L', ADC_LIGHT,         "light sensor (switch AD2)"},
	{'S', ADC_SMOKE,         "smoke sensor (switch AD4)"},
	{'P', ADC_POTENTIOMETER, "potentiometer (no switch)"}
};

int main(void)
{
	const size_t count = sizeof(sensors) / sizeof(sensors[0]);
	size_t i;
	int option, fd;
	double volts;

	for (i = 0; i < count; ++i) {
		if (adc_supported(sensors[i].sensor))
			printf("%c: %s\n", sensors[i].option, sensors[i].description);
	}
	fprintf(stderr, "input type: ");
	option = getchar();
	for (i = 0; i < count; ++i) {
		if (option == sensors[i].option && adc_supported(sensors[i].sensor))
			break;
	}
	if (i == count) {
		fprintf(stderr, "Unsupported sensor\n");
		return 1;
	}

	fd = adc_open(sensors[i].sensor);
	if (fd < 0) {
		perror("adc_open");
		return 1;
	}
	while (adc_read_voltage(fd, &volts) == 0) {
		printf("Vol: %.2fV\n", volts);
		sleep(1);
	}
	perror("adc_read_voltage");
	close(fd);
	return 1;
}
