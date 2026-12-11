/*
 * Сбоев Даниил Игоревич, группа бОТИ-261
 */

/*
 * Программа контроля облачной инфраструктуры.
 * Рассчитывает Q = ln(X[i] / X[i-k]) для WEB, DBS и IOP
 * и выявляет одновременные тревоги.
 */

#include <stdio.h>
#include <math.h>
#include <locale.h>

#define COMPONENT_COUNT 3       /* число компонентов */
#define POINT_COUNT 5           /* число отсчётов в тестовых наборах */
#define NAME_LEN 4              /* длина кода с завершающим нулём */
#define DEFAULT_K 1             /* период сравнения по умолчанию */
#define MAX_K (POINT_COUNT - 1) /* максимальный период сравнения */
#define DEFAULT_L 1.0           /* порог нормы по умолчанию */
#define EPS 1e-9                /* допуск при проверке делителя */

#define CALC_OK (-1)           /* показатель вычислен */
#define STATE_NONE 0           /* нет пары для расчёта */
#define STATE_NORMAL 1         /* показатель в пределах нормы */
#define STATE_ALARM 2          /* показатель за пределами нормы */
#define STATE_DIV_ZERO 3       /* деление на ноль */
#define STATE_BAD_LOG 4        /* аргумент логарифма не положителен */
#define INCIDENT_ALL_ALARM 1   /* тип инцидента: тревога всех трёх */

#define DATASET_CONTROL 1      /* контрольный набор варианта 25 */
#define DATASET_ERRORS 2       /* тестовый набор с ошибками */
#define MENU_EXIT 0            /* завершить программу */
#define MENU_RUN 1             /* выполнить расчёт */
#define MENU_DATASET 2         /* выбрать набор данных */
#define MENU_SET_K 3           /* задать период сравнения */
#define MENU_SET_L 4           /* задать порог нормы */
#define MENU_RESET 5           /* сбросить настройки */

typedef struct {
	int time;                  /* номер отсчёта */
	int type;                  /* тип инцидента */
} Incident;

typedef struct {
	int time;                  /* номер отсчёта */
	float value;               /* исходное значение */
	double q;                  /* показатель при успешном расчёте */
	int status;                /* состояние или причина отсутствия Q */
} Measurement;

typedef struct {
	char name[NAME_LEN];                 /* код компонента */
	int count;                           /* число измерений */
	Measurement measures[POINT_COUNT];   /* ряд в порядке времени */
} Component;

int calc_q(float current, float previous, double *pq);
int check_component(Component *pcomp, int k, double limit);
int is_incident(const int pstates[]);
void run_analysis(int dataset, int k, double limit);
int print_component_table(const Component *pcomp, int k);
void print_timeline(const Component pcomponents[]);
const char *state_name(int status);
int read_int_range(const char *pprompt, int min_val, int max_val);
double read_positive_double(const char *pprompt);

/*
 * Меню: выбирает набор данных, настройки и запуск анализа.
 * Параметров нет. Возвращает 0 при завершении программы.
 */
int main(void) {
	int dataset = DATASET_CONTROL; /* выбранный набор */
	int k = DEFAULT_K;             /* период сравнения */
	double limit = DEFAULT_L;      /* порог нормы */
	int choice;                    /* пункт меню */

	setlocale(LC_ALL, "Russian");
	setlocale(LC_NUMERIC, "C");

	puts("Программа контроля облачной инфраструктуры\n"
		"Назначение: расчёт показателя Q и выявление инцидентов\n"
		"Вариант 25: компоненты WEB, DBS, IOP, Q[i] = ln(X[i] / X[i-k])\n");

	while (1) {
		printf("Режим: набор %d (%s), k = %d, L = %.2f\n", dataset,
			dataset == DATASET_CONTROL ? "вариант 25" : "тест ошибок",
			k, limit);
		puts("1 - Выполнить расчёт\n"
			"2 - Выбрать набор данных (1 - вариант 25, 2 - тест ошибок)\n"
			"3 - Задать период сравнения k\n"
			"4 - Задать порог нормы L\n"
			"5 - Сбросить настройки по умолчанию\n"
			"0 - Выход");
		choice = read_int_range("Выберите действие: ", MENU_EXIT,
			MENU_RESET);
		if (choice == MENU_EXIT || choice == EOF) {
			break;
		}

		switch (choice) {
		case MENU_RUN: /* расчёт с текущими настройками */
			run_analysis(dataset, k, limit);
			break;
		case MENU_DATASET: /* выбор набора */
			dataset = read_int_range("Номер набора (1 или 2): ",
				DATASET_CONTROL, DATASET_ERRORS);
			break;
		case MENU_SET_K: /* выбор периода */
			k = read_int_range("Введите период k (от 1 до 4): ",
				DEFAULT_K, MAX_K);
			break;
		case MENU_SET_L: /* выбор порога */
			limit = read_positive_double(
				"Введите положительный порог L: ");
			break;
		case MENU_RESET: /* параметры варианта 25 */
			dataset = DATASET_CONTROL;
			k = DEFAULT_K;
			limit = DEFAULT_L;
			puts("Настройки сброшены.");
			break;
		default: /* неизвестное действие */
			puts("Неверный пункт меню.");
			break;
		}
		if (dataset == EOF || k == EOF || limit == 0.0) {
			break;
		}
		puts("");
	}

	puts("Работа программы завершена.");
	return 0;
}

/*
 * Вычисляет логарифм отношения current к previous.
 * current и previous — значения X[i] и X[i-k]; pq — адрес результата.
 * Возвращает CALC_OK или код ошибки, в случае ошибки не изменяет *pq.
 */
int calc_q(float current, float previous, double *pq) {
	double ratio; /* отношение двух измерений */

	if (fabs(previous) < EPS) {
		return STATE_DIV_ZERO;
	}
	ratio = (double)current / previous;
	if (ratio <= 0.0) {
		return STATE_BAD_LOG;
	}
	*pq = log(ratio);
	return CALC_OK;
}

/*
 * Заполняет результаты ряда pcomp для периода k и порога limit.
 * Первые k измерений не имеют пары. Возвращает число найденных Q.
 */
int check_component(Component *pcomp, int k, double limit) {
	int i;
	int count = 0; /* число успешных вычислений */

	for (i = k; i < pcomp->count; i++) {
		Measurement *pmeasure = &pcomp->measures[i]; /* текущая запись */

		pmeasure->status = calc_q(pmeasure->value,
			pcomp->measures[i - k].value, &pmeasure->q);
		if (pmeasure->status == CALC_OK) {
			pmeasure->status = fabs(pmeasure->q) > limit
				? STATE_ALARM : STATE_NORMAL;
			count++;
		}
	}
	return count;
}

/*
 * Проверяет состояния pstates всех компонентов на одном отсчёте.
 * Возвращает 1, если все в тревоге, иначе 0.
 */
int is_incident(const int pstates[]) {
	int i;

	for (i = 0; i < COMPONENT_COUNT; i++) {
		if (pstates[i] != STATE_ALARM) {
			return 0;
		}
	}
	return 1;
}

/*
 * Рассчитывает и выводит результаты набора dataset с периодом k
 * и порогом limit. Ничего не возвращает.
 */
void run_analysis(int dataset, int k, double limit) {
	/* Оба набора уже упорядочены по времени внутри каждого ряда. */
	Component control[COMPONENT_COUNT] = {
		{"WEB", POINT_COUNT - 1, {
			{1, 41.9f, 0.0, STATE_NONE}, {3, 48.3f, 0.0, STATE_NONE},
			{4, 48.8f, 0.0, STATE_NONE}, {5, 49.3f, 0.0, STATE_NONE}
		}},
		{"DBS", POINT_COUNT, {
			{1, 57.4f, 0.0, STATE_NONE}, {2, 55.4f, 0.0, STATE_NONE},
			{3, 53.4f, 0.0, STATE_NONE}, {4, 51.4f, 0.0, STATE_NONE},
			{5, 54.8f, 0.0, STATE_NONE}
		}},
		{"IOP", POINT_COUNT - 1, {
			{1, 30.2f, 0.0, STATE_NONE}, {2, 29.5f, 0.0, STATE_NONE},
			{3, 34.1f, 0.0, STATE_NONE}, {5, 32.6f, 0.0, STATE_NONE}
		}}
	};
	Component errors[COMPONENT_COUNT] = {
		{"WEB", POINT_COUNT, {
			{1, 10.0f, 0.0, STATE_NONE}, {2, 30.0f, 0.0, STATE_NONE},
			{3, 0.0f, 0.0, STATE_NONE}, {4, 15.0f, 0.0, STATE_NONE},
			{5, -5.0f, 0.0, STATE_NONE}
		}},
		{"DBS", POINT_COUNT, {
			{1, 40.0f, 0.0, STATE_NONE}, {2, 10.0f, 0.0, STATE_NONE},
			{3, 12.0f, 0.0, STATE_NONE}, {4, 12.5f, 0.0, STATE_NONE},
			{5, 0.0f, 0.0, STATE_NONE}
		}},
		{"IOP", POINT_COUNT, {
			{1, 5.0f, 0.0, STATE_NONE}, {2, 20.0f, 0.0, STATE_NONE},
			{3, 21.0f, 0.0, STATE_NONE}, {4, 19.0f, 0.0, STATE_NONE},
			{5, 18.0f, 0.0, STATE_NONE}
		}}
	};
	/* Результаты записываются прямо в выбранный набор. */
	Component *pcomponents = dataset == DATASET_CONTROL ? control : errors;
	int i;
	int q_count = 0;     /* число рассчитанных Q */
	int error_count = 0; /* число ошибок вычисления */

	printf("\nПараметры: k = %d, L = %.2f, норма: [%.2f; %.2f]\n",
		k, limit, -limit, limit);
	puts("\nТаблица 1. Расчёт показателя Q по измерениям\n"
		"Компонент Время i X[i]  Время i-k X[i-k] Q        Состояние");
	for (i = 0; i < COMPONENT_COUNT; i++) {
		q_count += check_component(&pcomponents[i], k, limit);
		error_count += print_component_table(&pcomponents[i], k);
	}
	print_timeline(pcomponents);
	printf("\nРассчитано значений Q: %d, ошибок вычислений: %d\n",
		q_count, error_count);
}

/*
 * Выводит строки расчёта для ряда pcomp, сравнивая с шагом k.
 * Возвращает число строк с ошибками вычисления.
 */
int print_component_table(const Component *pcomp, int k) {
	int i;
	int errors = 0; /* число строк с ошибками */

	for (i = 0; i < pcomp->count; i++) {
		const Measurement *pmeasure = &pcomp->measures[i]; /* измерение */
		int status = pmeasure->status;                     /* результат */

		printf("%-9s %-7d %-5.1f ", pcomp->name, pmeasure->time,
			pmeasure->value);
		if (i < k) {
			printf("%-9s %-6s нет Q    пропуск (первые k)\n", "-", "-");
			continue;
		}
		printf("%-9d %-6.1f ", pcomp->measures[i - k].time,
			pcomp->measures[i - k].value);
		if (status == STATE_DIV_ZERO || status == STATE_BAD_LOG) {
			printf("ОШИБКА   %s\n", status == STATE_DIV_ZERO
				? "деление на 0" : "аргумент ln <= 0");
			errors++;
		} else {
			printf("%-8.4f %s\n", pmeasure->q, state_name(status));
		}
	}
	return errors;
}

/*
 * Выводит состояния рядов pcomponents по общему времени и журнал.
 * Сопоставляет только записи одного отсчёта. Ничего не возвращает.
 */
void print_timeline(const Component pcomponents[]) {
	Incident incidents[POINT_COUNT];      /* журнал инцидентов */
	int positions[COMPONENT_COUNT] = {0}; /* индексы следующих измерений */
	int states[COMPONENT_COUNT];          /* состояния текущего отсчёта */
	int count = 0;                        /* число записей в журнале */
	int time;                             /* номер отсчёта */
	int i;

	puts("\nТаблица 2. Состояния компонентов по отсчётам\n"
		"Время\tWEB\tDBS\tIOP\tИнцидент");
	for (time = 1; time <= POINT_COUNT; time++) {
		printf("%d\t", time);
		for (i = 0; i < COMPONENT_COUNT; i++) {
			const Component *pcomp = &pcomponents[i]; /* текущий ряд */
			int pos = positions[i];                   /* индекс в ряду */

			states[i] = STATE_NONE;
			if (pos < pcomp->count && pcomp->measures[pos].time == time) {
				states[i] = pcomp->measures[pos].status;
				positions[i]++;
			}
			printf("%s\t", state_name(states[i]));
		}
		if (is_incident(states)) {
			incidents[count].time = time;
			incidents[count].type = INCIDENT_ALL_ALARM;
			count++;
			puts("ДА");
		} else {
			puts("нет");
		}
	}

	puts("\nЖурнал инцидентов:");
	if (count == 0) {
		puts("Инцидентов не обнаружено.");
	}
	for (i = 0; i < count; i++) {
		printf("Время %d, тип %d\n", incidents[i].time, incidents[i].type);
	}
}

/*
 * Возвращает текстовое название состояния status для таблицы.
 */
const char *state_name(int status) {

	if (status == STATE_NORMAL) {
		return "НОРМА";
	}
	if (status == STATE_ALARM) {
		return "ТРЕВОГА";
	}
	return status == STATE_NONE ? "нет Q" : "ОШИБКА";
}

/*
 * Показывает pprompt, принимает целое число от min_val до max_val.
 * Возвращает введённое число либо EOF при завершении ввода.
 */
int read_int_range(const char *pprompt, int min_val, int max_val) {
	int value; /* введённое число */
	int items; /* результат scanf */
	int ch;    /* символ до конца строки */

	while (1) {
		printf("%s", pprompt);
		items = scanf("%d", &value);
		while ((ch = getchar()) != '\n' && ch != EOF) {
		}
		if (items == 1 && value >= min_val && value <= max_val) {
			return value;
		}
		if (ch == EOF) {
			return EOF;
		}
		printf("Ошибка: введите целое число от %d до %d.\n",
			min_val, max_val);
	}
}

/*
 * Показывает pprompt, принимает положительный вещественный порог.
 * Возвращает введённое число либо 0 при завершении ввода.
 */
double read_positive_double(const char *pprompt) {
	double value; /* введённый порог */
	int items;    /* результат scanf */
	int ch;       /* символ до конца строки */

	while (1) {
		printf("%s", pprompt);
		items = scanf("%lf", &value);
		while ((ch = getchar()) != '\n' && ch != EOF) {
		}
		if (items == 1 && value > 0.0) {
			return value;
		}
		if (ch == EOF) {
			return 0.0;
		}
		puts("Ошибка: введите число больше нуля.");
	}
}
