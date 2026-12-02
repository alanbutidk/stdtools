/* clicalc - command line calculator and equation solver
 *
 * Usage: clicalc <expression> [var=val ...] [--algo NAME]
 *        clicalc --algo-list | --fn-list | --help | --version
 */

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32) || defined(_WIN64)
#include <windows.h>
#endif

#define MAX_VARS 26
#define MAX_EQS 26
#define EPS 1e-12
#define RESID_TOL 1e-7

#define RED "\033[31m"
#define GREEN "\033[32m"
#define CYAN "\033[36m"
#define YELLOW "\033[33m"
#define RESET "\033[0m"

static char g_fact_overflow[1024] = {0};

void __e(void) {
#if defined(_WIN32) || defined(_WIN64)
  HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
  DWORD dwMode = 0;
  GetConsoleMode(hOut, &dwMode);
  dwMode |= ENABLE_VIRTUAL_TERMINAL_PROCESSING;
  SetConsoleMode(hOut, dwMode);
#else
  return;
#endif
}

/* tracks whether the last-produced value is an untouched a\b fraction */
static double g_frac_num = 0, g_frac_den = 1;
static int g_frac_live = 0;

static void die(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  fputs(RED "Error: ", stderr);
  vfprintf(stderr, fmt, ap);
  fputs("\n" RESET, stderr);
  va_end(ap);
  exit(1);
}

/* prints a\b as a reduced fraction when that's exactly what the value is;
   otherwise falls back to the normal integer/decimal rendering */
static void print_num(double v) {
  if (isnan(v)) {
    printf("nan");
    return;
  }
  if (isinf(v)) {
    if (v > 0 && g_fact_overflow[0] != '\0') {
      printf("%s", g_fact_overflow);
    } else {
      printf(v > 0 ? "inf" : "-inf");
    }
    return;
  }

  if (g_frac_live && fabs(g_frac_den) >= 1.0 && fabs(g_frac_num) < 1e15 &&
      fabs(g_frac_num - round(g_frac_num)) < 1e-9 &&
      fabs(g_frac_den - round(g_frac_den)) < 1e-9) {
    long long n = (long long)llround(g_frac_num);
    long long d = (long long)llround(g_frac_den);
    if (d < 0) {
      n = -n;
      d = -d;
    }
    long long ga = llabs(n), gb = d;
    while (gb) {
      long long t = ga % gb;
      ga = gb;
      gb = t;
    }
    if (ga > 1) {
      n /= ga;
      d /= ga;
    }
    if (d == 1)
      printf("%lld", n);
    else
      printf("%lld/%lld", n, d);
    return;
  }

  if (fabs(v) < 1e15 && fabs(v - round(v)) < 1e-9) {
    printf("%lld", (long long)llround(v));
  } else {
    printf("%.10g", v);
  }
}

struct Var {
  char name;
  double val;
};
static struct Var vars[1028];
static int var_count = 0;

static double get_var_val(char name) {
  for (int i = 0; i < var_count; i++)
    if (vars[i].name == name)
      return vars[i].val;
  return 0.0;
}

static void set_var_val(char name, double val) {
  for (int i = 0; i < var_count; i++) {
    if (vars[i].name == name) {
      vars[i].val = val;
      return;
    }
  }
  if (var_count < (int)(sizeof vars / sizeof vars[0])) {
    vars[var_count].name = name;
    vars[var_count].val = val;
    var_count++;
  }
}

static long long as_int(double v, const char *who) {
  if (fabs(v - round(v)) > 1e-9)
    die("%s needs a whole number, got %.10g", who, v);
  return (long long)llround(v);
}

static double f_ln(double x) { return log(x); }
static double f_log10(double x) { return log10(x); }
static double f_sign(double x) { return (x > 0) - (x < 0); }
static double f_deg(double x) { return x * 180.0 / M_PI; }
static double f_rad(double x) { return x * M_PI / 180.0; }

static double f_fact(double x) {
  if (x < 0)
    die("factorial of a negative number");

  if (x > 170.0) {
    long double lx = (long double)x;
    long double log10_val = lgammal(x + 1.0L) / 2.30258509299404568402L;
    long double exp10 = floorl(log10_val);
    long double mantissa = pow(10.0L, log10_val - exp10);
    if (mantissa >= 10.0L) {
      mantissa /= 10.0L;
      exp10 += 1.0L;
    }
    snprintf(g_fact_overflow, sizeof(g_fact_overflow), "%.9fe+%.0f",
             (double)mantissa, (double)exp10);
    return INFINITY;
  }

  if (fabs(x - round(x)) < 1e-9) {
    long long n = (long long)llround(x);
    double r = 1.0;
    for (long long i = 2; i <= n; i++)
      r *= (double)i;
    return r;
  }
  return tgamma(x + 1.0);
}

static double f_gcd(double a, double b) {
  long long x = llabs(as_int(a, "gcd")), y = llabs(as_int(b, "gcd"));
  while (y) {
    long long t = x % y;
    x = y;
    y = t;
  }
  return (double)x;
}

static double f_lcm(double a, double b) {
  double g = f_gcd(a, b);
  if (g == 0)
    return 0;
  return fabs((double)as_int(a, "lcm") * (double)as_int(b, "lcm")) / g;
}

static double f_min(double a, double b) { return a < b ? a : b; }
static double f_max(double a, double b) { return a > b ? a : b; }
static double f_mod(double a, double b) {
  if (b == 0)
    die("modulo by zero");
  return fmod(a, b);
}
static double f_root(double x, double n) {
  if (n == 0)
    die("zeroth root");
  return pow(x, 1.0 / n);
}
static double f_logb(double b, double x) {
  if (b <= 0 || b == 1)
    die("bad logarithm base %.10g", b);
  return log(x) / log(b);
}

typedef struct {
  const char *name;
  int arity;
  double (*f1)(double);
  double (*f2)(double, double);
  const char *desc;
} Func;

static const Func funcs[] = {
    {"sqrt", 1, sqrt, NULL, "square root"},
    {"cbrt", 1, cbrt, NULL, "cube root"},
    {"abs", 1, fabs, NULL, "absolute value"},
    {"floor", 1, floor, NULL, "round toward -inf"},
    {"ceil", 1, ceil, NULL, "round toward +inf"},
    {"round", 1, round, NULL, "round to nearest"},
    {"trunc", 1, trunc, NULL, "drop the fractional part"},
    {"sign", 1, f_sign, NULL, "-1, 0 or 1"},
    {"exp", 1, exp, NULL, "e raised to x"},
    {"ln", 1, f_ln, NULL, "natural logarithm"},
    {"log", 1, f_log10, NULL, "base-10 logarithm"},
    {"log2", 1, log2, NULL, "base-2 logarithm"},
    {"sin", 1, sin, NULL, "sine (radians)"},
    {"cos", 1, cos, NULL, "cosine (radians)"},
    {"tan", 1, tan, NULL, "tangent (radians)"},
    {"asin", 1, asin, NULL, "inverse sine"},
    {"acos", 1, acos, NULL, "inverse cosine"},
    {"atan", 1, atan, NULL, "inverse tangent"},
    {"sinh", 1, sinh, NULL, "hyperbolic sine"},
    {"cosh", 1, cosh, NULL, "hyperbolic cosine"},
    {"tanh", 1, tanh, NULL, "hyperbolic tangent"},
    {"deg", 1, f_deg, NULL, "radians to degrees"},
    {"rad", 1, f_rad, NULL, "degrees to radians"},
    {"fact", 1, f_fact, NULL, "factorial (gamma for non-integers)"},
    {"pow", 2, NULL, pow, "pow(x,y) = x to the y"},
    {"min", 2, NULL, f_min, "smaller of two values"},
    {"max", 2, NULL, f_max, "larger of two values"},
    {"hypot", 2, NULL, hypot, "sqrt(x*x + y*y)"},
    {"atan2", 2, NULL, atan2, "angle of the point (y,x)"},
    {"mod", 2, NULL, f_mod, "floating point remainder"},
    {"gcd", 2, NULL, f_gcd, "greatest common divisor"},
    {"lcm", 2, NULL, f_lcm, "least common multiple"},
    {"root", 2, NULL, f_root, "root(x,n) = nth root of x"},
    {"logb", 2, NULL, f_logb, "logb(b,x) = log of x in base b"},
};
static const int func_count = (int)(sizeof funcs / sizeof funcs[0]);

typedef struct {
  const char *name;
  double val;
  const char *desc;
} Const;

static const Const consts[] = {
    {"pi", M_PI, "3.14159..."},
    {"tau", 2 * M_PI, "2*pi"},
    {"e", M_E, "2.71828..."},
    {"phi", 1.6180339887498948482, "golden ratio"},
    {"inf", INFINITY, "positive infinity"},
};
static const int const_count = (int)(sizeof consts / sizeof consts[0]);

static const Func *find_func(const char *name) {
  for (int i = 0; i < func_count; i++)
    if (strcmp(funcs[i].name, name) == 0)
      return &funcs[i];
  return NULL;
}

static int find_const(const char *name, double *out) {
  for (int i = 0; i < const_count; i++) {
    if (strcmp(consts[i].name, name) == 0) {
      if (out)
        *out = consts[i].val;
      return 1;
    }
  }
  return 0;
}

static double parse_statements(const char **p);
static double parse_compare(const char **p);
static double parse_bitwise(const char **p);
static double parse_expr(const char **p);
static double parse_term(const char **p);
static double parse_exponent(const char **p);
static double parse_postfix(const char **p);
static double parse_factor(const char **p);

static void skip_ws(const char **p) {
  while (isspace((unsigned char)**p))
    (*p)++;
}

static int read_ident(const char **p, char *buf, size_t n) {
  size_t i = 0;
  if (!isalpha((unsigned char)**p) && **p != '_')
    return 0;
  while ((isalnum((unsigned char)**p) || **p == '_') && i + 1 < n)
    buf[i++] = *(*p)++;
  buf[i] = '\0';
  return (int)i;
}

static double parse_statements(const char **p) {
  double val = 0;
  while (1) {
    skip_ws(p);
    if (**p == '\0')
      break;

    const char *ahead = *p;
    skip_ws(&ahead);
    /* single-letter assignment, but not '==' and not a function call */
    if (isalpha((unsigned char)*ahead) && *(ahead + 1) == '=' &&
        *(ahead + 2) != '=') {
      char vname = *ahead;
      *p = ahead + 2;
      val = parse_compare(p);
      set_var_val(vname, val);
    } else {
      val = parse_compare(p);
    }

    skip_ws(p);
    if (**p == ';')
      (*p)++;
    else
      break;
  }
  return val;
}

/* relational operators, lowest precedence; yield 1 or 0 */
static double parse_compare(const char **p) {
  double val = parse_bitwise(p);
  while (1) {
    skip_ws(p);
    char a = **p, b = *(*p + 1);
    int op = 0; /* 1 ==  2 !=  3 <=  4 >=  5 <  6 > */
    if (a == '=' && b == '=') {
      op = 1;
      *p += 2;
    } else if (a == '!' && b == '=') {
      op = 2;
      *p += 2;
    } else if (a == '<' && b == '=') {
      op = 3;
      *p += 2;
    } else if (a == '>' && b == '=') {
      op = 4;
      *p += 2;
    } else if (a == '<' && b != '<') {
      op = 5;
      *p += 1;
    } else if (a == '>' && b != '>') {
      op = 6;
      *p += 1;
    } else
      break;

    double rhs = parse_bitwise(p);
    switch (op) {
    case 1:
      val = fabs(val - rhs) < 1e-12;
      break;
    case 2:
      val = fabs(val - rhs) >= 1e-12;
      break;
    case 3:
      val = val <= rhs;
      break;
    case 4:
      val = val >= rhs;
      break;
    case 5:
      val = val < rhs;
      break;
    default:
      val = val > rhs;
      break;
    }
    g_frac_live = 0;
  }
  return val;
}

static double parse_bitwise(const char **p) {
  double val = parse_expr(p);
  skip_ws(p);

  while (**p == '&' || **p == '|' || **p == '^' || **p == '<' || **p == '>') {
    char op = **p;

    if (op == '<' && *(*p + 1) == '<') {
      *p += 2;
      val = (double)(as_int(val, "<<") << as_int(parse_expr(p), "<<"));
    } else if (op == '>' && *(*p + 1) == '>') {
      *p += 2;
      val = (double)(as_int(val, ">>") >> as_int(parse_expr(p), ">>"));
    } else if (op == '&' || op == '|' || op == '^') {
      (*p)++;
      long long a = as_int(val, "bitwise operator");
      long long b = as_int(parse_expr(p), "bitwise operator");
      if (op == '&')
        val = (double)(a & b);
      else if (op == '|')
        val = (double)(a | b);
      else
        val = (double)(a ^ b);
    } else {
      break;
    }
    g_frac_live = 0;
    skip_ws(p);
  }
  return val;
}

static double parse_expr(const char **p) {
  double val = parse_term(p);
  skip_ws(p);
  while (**p == '+' || **p == '-') {
    char op = **p;
    (*p)++;
    double next_val = parse_term(p);
    if (op == '+')
      val += next_val;
    else
      val -= next_val;
    g_frac_live = 0;
    skip_ws(p);
  }
  return val;
}

static double parse_term(const char **p) {
  double val = parse_exponent(p);
  skip_ws(p);
  while (**p == '*' || **p == '/' || **p == '\\' || **p == '%') {
    if (**p == '*' && *(*p + 1) == '*')
      break; /* exponent */
    if (**p == '%' && *(*p + 1) == '%')
      break; /* percent postfix */
    char op = **p;
    (*p)++;
    double next_val = parse_exponent(p);
    if (op == '*') {
      val *= next_val;
    } else if (op == '%') {
      if (next_val == 0)
        die("Modulo by zero");
      val = fmod(val, next_val);
    } else if (op == '\\') {
      if (next_val == 0)
        die("Division by zero");
      g_frac_num = val;
      g_frac_den = next_val;
      g_frac_live = 1;
      val /= next_val;
      skip_ws(p);
      continue;
    } else {
      if (next_val == 0)
        die("Division by zero");
      val /= next_val;
    }
    g_frac_live = 0;
    skip_ws(p);
  }
  return val;
}

static double parse_exponent(const char **p) {
  double val = parse_postfix(p);
  skip_ws(p);
  if (**p == '*' && *(*p + 1) == '*') {
    *p += 2;
    val = pow(val, parse_exponent(p)); /* right associative */
    g_frac_live = 0;
  }
  return val;
}

static double parse_postfix(const char **p) {
  double val = parse_factor(p);
  while (1) {
    skip_ws(p);
    if (**p == '%' && *(*p + 1) == '%') {
      *p += 2;
      val /= 100.0;
      g_frac_live = 0;
    } else if (**p == '!' && *(*p + 1) != '=') {
      (*p)++;
      val = f_fact(val);
      g_frac_live = 0;
    } else
      break;
  }
  return val;
}

static double parse_factor(const char **p) {
  skip_ws(p);

  if (**p == '-') {
    (*p)++;
    double v = -parse_factor(p);
    g_frac_live = 0;
    return v;
  }
  if (**p == '+') {
    (*p)++;
    double v = parse_factor(p);
    g_frac_live = 0;
    return v;
  }
  if (**p == '~') {
    (*p)++;
    double v = (double)(~as_int(parse_factor(p), "~"));
    g_frac_live = 0;
    return v;
  }

  if (**p == '(') {
    (*p)++;
    double val = parse_statements(p);
    skip_ws(p);
    if (**p != ')')
      die("Missing ')'");
    (*p)++;
    return val;
  }

  if (isalpha((unsigned char)**p) || **p == '_') {
    char name[64];
    read_ident(p, name, sizeof name);

    const Func *fn = find_func(name);
    if (fn) {
      skip_ws(p);
      if (**p != '(')
        die("'%s' must be called like %s(...)", name, name);
      (*p)++;
      double a = parse_compare(p);
      double b = 0;
      skip_ws(p);
      if (fn->arity == 2) {
        if (**p != ',')
          die("%s() takes 2 arguments", name);
        (*p)++;
        b = parse_compare(p);
        skip_ws(p);
      }
      if (**p != ')')
        die("Missing ')' after %s(", name);
      (*p)++;
      g_frac_live = 0;
      return fn->arity == 1 ? fn->f1(a) : fn->f2(a, b);
    }

    double cv;
    if (find_const(name, &cv)) {
      g_frac_live = 0;
      return cv;
    }

    if (name[1] == '\0') {
      g_frac_live = 0;
      return get_var_val(name[0]);
    }
    die("Unknown name '%s'", name);
  }

  if (**p == '0' && (*(*p + 1) == 'x' || *(*p + 1) == 'X')) {
    *p += 2;
    double val = 0;
    if (!isxdigit((unsigned char)**p))
      die("Empty hex literal");
    while (isxdigit((unsigned char)**p)) {
      int d = isdigit((unsigned char)**p)
                  ? **p - '0'
                  : tolower((unsigned char)**p) - 'a' + 10;
      val = val * 16 + d;
      (*p)++;
    }
    g_frac_live = 0;
    return val;
  }

  if (**p == '0' && (*(*p + 1) == 'b' || *(*p + 1) == 'B')) {
    *p += 2;
    double val = 0;
    if (**p != '0' && **p != '1')
      die("Empty binary literal");
    while (**p == '0' || **p == '1') {
      val = val * 2 + (**p - '0');
      (*p)++;
    }
    g_frac_live = 0;
    return val;
  }

  /* legacy octal: a leading 0 followed by octal digits, but 0.5 stays decimal
   */
  if (**p == '0' && *(*p + 1) >= '0' && *(*p + 1) <= '7') {
    (*p)++;
    double val = 0;
    while (**p >= '0' && **p <= '7') {
      val = val * 8 + (**p - '0');
      (*p)++;
    }
    g_frac_live = 0;
    return val;
  }

  if (isdigit((unsigned char)**p) ||
      (**p == '.' && isdigit((unsigned char)*(*p + 1)))) {
    char *end;
    double val = strtod(*p, &end);
    *p = end;
    g_frac_live = 0;
    return val;
  }

  die("Unexpected character '%c'", **p ? **p : '?');
  return 0;
}

/* evaluate a whole string, complaining about trailing junk */
static double eval_str(const char *s) {
  const char *p = s;
  g_frac_live = 0;
  double v = parse_statements(&p);
  skip_ws(&p);
  if (*p != '\0')
    die("Unexpected character '%c'", *p);
  return v;
}

typedef enum { K_AUTO, K_LINEAR, K_ROOT } AlgoKind;

typedef struct {
  const char *name;
  AlgoKind kind;
  const char *desc;
} Algo;

static const Algo algos[] = {
    {"auto", K_AUTO,
     "Gaussian elimination, falling back to Newton when a single unknown turns "
     "out nonlinear (default)"},
    {"gauss", K_LINEAR,
     "Gaussian elimination, partial pivoting, back substitution"},
    {"gauss-jordan", K_LINEAR,
     "Reduction all the way to reduced row echelon form"},
    {"lu", K_LINEAR,
     "LU decomposition (Doolittle) then forward/back substitution"},
    {"cramer", K_LINEAR,
     "Cramer's rule; one determinant per unknown, slow but textbook"},
    {"jacobi", K_LINEAR,
     "Jacobi iteration; needs a diagonally dominant system"},
    {"gauss-seidel", K_LINEAR,
     "Gauss-Seidel iteration; same caveat, converges faster"},
    {"newton", K_ROOT,
     "Newton-Raphson with a numeric derivative; one unknown, nonlinear ok"},
    {"secant", K_ROOT, "Secant method; like Newton but no derivative needed"},
    {"bisect", K_ROOT,
     "Bisection over a scanned bracket; slow, but cannot diverge"},
};
static const int algo_count = (int)(sizeof algos / sizeof algos[0]);

static const Algo *find_algo(const char *name) {
  for (int i = 0; i < algo_count; i++)
    if (strcmp(algos[i].name, name) == 0)
      return &algos[i];
  return NULL;
}

#define SOLVE_OK 0
#define SOLVE_SINGULAR -1
#define SOLVE_DIVERGED -2

static void copy_mat(int n, double dst[][MAX_VARS + 1],
                     double src[][MAX_VARS + 1]) {
  for (int i = 0; i < n; i++)
    for (int j = 0; j <= n; j++)
      dst[i][j] = src[i][j];
}

static int pivot_rows(int n, double A[][MAX_VARS + 1], int col) {
  int best = col;
  for (int k = col + 1; k < n; k++)
    if (fabs(A[k][col]) > fabs(A[best][col]))
      best = k;
  if (fabs(A[best][col]) < EPS)
    return 0;
  if (best != col)
    for (int j = 0; j <= n; j++) {
      double t = A[col][j];
      A[col][j] = A[best][j];
      A[best][j] = t;
    }
  return 1;
}

static int lin_gauss(int n, double Ain[][MAX_VARS + 1], double *x) {
  double A[MAX_VARS][MAX_VARS + 1];
  copy_mat(n, A, Ain);

  for (int i = 0; i < n; i++) {
    if (!pivot_rows(n, A, i))
      return SOLVE_SINGULAR;
    for (int k = i + 1; k < n; k++) {
      double f = A[k][i] / A[i][i];
      if (f == 0)
        continue;
      for (int j = i; j <= n; j++)
        A[k][j] -= f * A[i][j];
    }
  }
  for (int i = n - 1; i >= 0; i--) {
    double acc = A[i][n];
    for (int j = i + 1; j < n; j++)
      acc -= A[i][j] * x[j];
    if (fabs(A[i][i]) < EPS)
      return SOLVE_SINGULAR;
    x[i] = acc / A[i][i];
  }
  return SOLVE_OK;
}

static int lin_gauss_jordan(int n, double Ain[][MAX_VARS + 1], double *x) {
  double A[MAX_VARS][MAX_VARS + 1];
  copy_mat(n, A, Ain);

  for (int i = 0; i < n; i++) {
    if (!pivot_rows(n, A, i))
      return SOLVE_SINGULAR;
    double piv = A[i][i];
    for (int j = i; j <= n; j++)
      A[i][j] /= piv;
    for (int k = 0; k < n; k++) {
      if (k == i || A[k][i] == 0)
        continue;
      double f = A[k][i];
      for (int j = i; j <= n; j++)
        A[k][j] -= f * A[i][j];
    }
  }
  for (int i = 0; i < n; i++)
    x[i] = A[i][n];
  return SOLVE_OK;
}

static int lin_lu(int n, double Ain[][MAX_VARS + 1], double *x) {
  double A[MAX_VARS][MAX_VARS + 1];
  copy_mat(n, A, Ain);

  int perm[MAX_VARS];
  for (int i = 0; i < n; i++)
    perm[i] = i;

  /* Doolittle in place, partial pivoting; column n carries b along */
  for (int i = 0; i < n; i++) {
    int best = i;
    for (int k = i + 1; k < n; k++)
      if (fabs(A[k][i]) > fabs(A[best][i]))
        best = k;
    if (fabs(A[best][i]) < EPS)
      return SOLVE_SINGULAR;
    if (best != i) {
      for (int j = 0; j <= n; j++) {
        double t = A[i][j];
        A[i][j] = A[best][j];
        A[best][j] = t;
      }
      int t = perm[i];
      perm[i] = perm[best];
      perm[best] = t;
    }
    for (int k = i + 1; k < n; k++) {
      A[k][i] /= A[i][i]; /* store L below diagonal */
      for (int j = i + 1; j <= n; j++)
        A[k][j] -= A[k][i] * A[i][j];
    }
  }
  for (int i = n - 1; i >= 0; i--) {
    double acc = A[i][n];
    for (int j = i + 1; j < n; j++)
      acc -= A[i][j] * x[j];
    x[i] = acc / A[i][i];
  }
  (void)perm;
  return SOLVE_OK;
}

static double determinant(int n, double Ain[][MAX_VARS + 1]) {
  double A[MAX_VARS][MAX_VARS + 1];
  copy_mat(n, A, Ain);

  double det = 1.0;
  for (int i = 0; i < n; i++) {
    int best = i;
    for (int k = i + 1; k < n; k++)
      if (fabs(A[k][i]) > fabs(A[best][i]))
        best = k;
    if (fabs(A[best][i]) < EPS)
      return 0.0;
    if (best != i) {
      for (int j = 0; j < n; j++) {
        double t = A[i][j];
        A[i][j] = A[best][j];
        A[best][j] = t;
      }
      det = -det;
    }
    det *= A[i][i];
    for (int k = i + 1; k < n; k++) {
      double f = A[k][i] / A[i][i];
      for (int j = i; j < n; j++)
        A[k][j] -= f * A[i][j];
    }
  }
  return det;
}

static int lin_cramer(int n, double A[][MAX_VARS + 1], double *x) {
  double D = determinant(n, A);
  if (fabs(D) < EPS)
    return SOLVE_SINGULAR;

  for (int c = 0; c < n; c++) {
    double M[MAX_VARS][MAX_VARS + 1];
    copy_mat(n, M, A);
    for (int i = 0; i < n; i++)
      M[i][c] = A[i][n];
    x[c] = determinant(n, M) / D;
  }
  return SOLVE_OK;
}

/* shared driver for Jacobi and Gauss-Seidel */
static int lin_iterative(int n, double Ain[][MAX_VARS + 1], double *x,
                         int seidel) {
  double A[MAX_VARS][MAX_VARS + 1];
  copy_mat(n, A, Ain);

  /* reorder rows so the diagonal is as strong as possible */
  for (int i = 0; i < n; i++)
    if (!pivot_rows(n, A, i))
      return SOLVE_SINGULAR;

  double cur[MAX_VARS], nxt[MAX_VARS];
  for (int i = 0; i < n; i++)
    cur[i] = 0.0;

  for (int iter = 0; iter < 20000; iter++) {
    double worst = 0.0;
    for (int i = 0; i < n; i++) {
      double acc = A[i][n];
      for (int j = 0; j < n; j++) {
        if (j == i)
          continue;
        acc -= A[i][j] * (seidel && j < i ? nxt[j] : cur[j]);
      }
      nxt[i] = acc / A[i][i];
      double d = fabs(nxt[i] - cur[i]);
      if (d > worst)
        worst = d;
      if (!isfinite(nxt[i]))
        return SOLVE_DIVERGED;
    }
    for (int i = 0; i < n; i++)
      cur[i] = nxt[i];
    if (worst < 1e-13) {
      for (int i = 0; i < n; i++)
        x[i] = cur[i];
      return SOLVE_OK;
    }
  }
  return SOLVE_DIVERGED;
}

static const char *g_left, *g_right;
static char g_unknown;

static double fx(double x) {
  set_var_val(g_unknown, x);
  const char *pl = g_left, *pr = g_right;
  return parse_statements(&pl) - parse_statements(&pr);
}

static int root_newton(double *out) {
  double x = 1.0;
  for (int i = 0; i < 200; i++) {
    double f = fx(x);
    if (fabs(f) < 1e-12) {
      *out = x;
      return SOLVE_OK;
    }
    double h = 1e-7 * (fabs(x) > 1 ? fabs(x) : 1.0);
    double d = (fx(x + h) - fx(x - h)) / (2 * h);
    if (fabs(d) < 1e-14 || !isfinite(d))
      return SOLVE_DIVERGED;
    double nx = x - f / d;
    if (!isfinite(nx))
      return SOLVE_DIVERGED;
    if (fabs(nx - x) < 1e-13) {
      *out = nx;
      return SOLVE_OK;
    }
    x = nx;
  }
  return SOLVE_DIVERGED;
}

static int root_secant(double *out) {
  double x0 = 0.0, x1 = 1.0;
  double f0 = fx(x0), f1 = fx(x1);
  for (int i = 0; i < 300; i++) {
    if (fabs(f1) < 1e-12) {
      *out = x1;
      return SOLVE_OK;
    }
    double den = f1 - f0;
    if (fabs(den) < 1e-15)
      return SOLVE_DIVERGED;
    double x2 = x1 - f1 * (x1 - x0) / den;
    if (!isfinite(x2))
      return SOLVE_DIVERGED;
    if (fabs(x2 - x1) < 1e-13) {
      *out = x2;
      return SOLVE_OK;
    }
    x0 = x1;
    f0 = f1;
    x1 = x2;
    f1 = fx(x1);
  }
  return SOLVE_DIVERGED;
}

static int root_bisect(double *out) {
  double lo = 0, hi = 0, flo = 0;
  int found = 0;

  /* walk outward from 0 in both directions so the nearest root wins */
  const double step = 0.25, limit = 1000.0;
  for (double r = 0; r <= limit && !found; r += step) {
    double probe[2][2] = {{r, r + step}, {-r - step, -r}};
    for (int s = 0; s < 2 && !found; s++) {
      double xa = probe[s][0], xb = probe[s][1];
      double fa = fx(xa), fb = fx(xb);
      if (fabs(fa) < 1e-14) {
        *out = xa;
        return SOLVE_OK;
      }
      if (fabs(fb) < 1e-14) {
        *out = xb;
        return SOLVE_OK;
      }
      if (!isfinite(fa) || !isfinite(fb))
        continue;
      if ((fa < 0) != (fb < 0)) {
        lo = xa;
        hi = xb;
        flo = fa;
        found = 1;
      }
    }
  }
  if (!found)
    return SOLVE_DIVERGED;

  for (int i = 0; i < 200; i++) {
    double mid = 0.5 * (lo + hi);
    double fm = fx(mid);
    if (fabs(fm) < 1e-14 || (hi - lo) < 1e-14) {
      *out = mid;
      return SOLVE_OK;
    }
    if ((flo < 0) != (fm < 0))
      hi = mid;
    else {
      lo = mid;
      flo = fm;
    }
  }
  *out = 0.5 * (lo + hi);
  return SOLVE_OK;
}

/* split on commas that are not inside parentheses */
static int split_eqs(const char *s, char *out[], int max) {
  int n = 0, depth = 0;
  const char *start = s;
  for (const char *p = s;; p++) {
    if (*p == '(')
      depth++;
    else if (*p == ')')
      depth--;
    if ((*p == ',' && depth == 0) || *p == '\0') {
      if (n >= max)
        return n;
      size_t len = (size_t)(p - start);
      char *piece = malloc(len + 1);
      memcpy(piece, start, len);
      piece[len] = '\0';
      out[n++] = piece;
      if (*p == '\0')
        break;
      start = p + 1;
    }
  }
  return n;
}

/* letters that are neither functions nor constants nor already known */
static int collect_unknowns(const char *s, const int *known, char *map) {
  int seen[256] = {0};
  int n = 0;
  const char *p = s;

  while (*p) {
    if (isdigit((unsigned char)*p)) {
      if (*p == '0' &&
          (p[1] == 'x' || p[1] == 'X' || p[1] == 'b' || p[1] == 'B')) {
        p += 2;
        while (isalnum((unsigned char)*p))
          p++;
      } else {
        char *end;
        strtod(p, &end);
        p = (end > p) ? end : p + 1;
      }
      continue;
    }
    if (isalpha((unsigned char)*p) || *p == '_') {
      char name[64];
      read_ident(&p, name, sizeof name);
      if (find_func(name) || find_const(name, NULL))
        continue;
      if (name[1] == '\0') {
        unsigned char c = (unsigned char)name[0];
        if (!known[c] && !seen[c] && n < MAX_VARS) {
          seen[c] = 1;
          map[n++] = (char)c;
        }
      }
      continue;
    }
    p++;
  }
  return n;
}

/* first '=' at paren depth 0 that is a real equals, not part of == != <= >= */
static const char *find_eq(const char *s) {
  int depth = 0;
  for (const char *p = s; *p; p++) {
    if (*p == '(')
      depth++;
    else if (*p == ')')
      depth--;
    else if (*p == '=' && depth == 0) {
      if (p[1] == '=') {
        p++;
        continue;
      }
      if (p > s &&
          (p[-1] == '=' || p[-1] == '!' || p[-1] == '<' || p[-1] == '>'))
        continue;
      return p;
    }
  }
  return NULL;
}

static char *left_of(const char *eq, const char **right) {
  const char *sign = find_eq(eq);
  if (!sign)
    return NULL;
  size_t len = (size_t)(sign - eq);
  char *l = malloc(len + 1);
  memcpy(l, eq, len);
  l[len] = '\0';
  *right = sign + 1;
  return l;
}

/* largest |L - R| over all equations at the current variable values */
static double residual(int num_eqs, char *eqs[]) {
  double worst = 0.0;
  for (int i = 0; i < num_eqs; i++) {
    const char *r;
    char *l = left_of(eqs[i], &r);
    if (!l)
      continue;
    const char *pl = l, *pr = r;
    double d = fabs(parse_statements(&pl) - parse_statements(&pr));
    free(l);
    double scale = 1.0 + fabs(d);
    if (d / scale > worst)
      worst = d / scale;
  }
  return worst;
}

static void list_algos(void) {
  printf(CYAN "Available algorithms (--algo NAME):\n" RESET);
  for (int i = 0; i < algo_count; i++) {
    const char *tag = algos[i].kind == K_ROOT     ? "[1 unknown, nonlinear]"
                      : algos[i].kind == K_LINEAR ? "[linear system]"
                                                  : "[either]";
    printf("  %-13s %-22s %s\n", algos[i].name, tag, algos[i].desc);
  }
}

static void list_funcs(void) {
  printf(CYAN "Functions:\n" RESET);
  for (int i = 0; i < func_count; i++)
    printf("  %-7s %d arg%s  %s\n", funcs[i].name, funcs[i].arity,
           funcs[i].arity == 1 ? " " : "s", funcs[i].desc);
  printf(CYAN "Constants:\n" RESET);
  for (int i = 0; i < const_count; i++)
    printf("  %-7s %s\n", consts[i].name, consts[i].desc);
  printf(CYAN "Operators:\n" RESET);
  printf(
      "  + - * / \\ %%      add, subtract, multiply, divide, divide, modulo\n");
  printf("  **              power (right associative)\n");
  printf("  %%%%              postfix percent: 50%%%% is 0.5\n");
  printf("  !               postfix factorial\n");
  printf("  & | ^ << >> ~   bitwise (operands must be whole numbers)\n");
  printf("  ;               statement separator, value of the last one wins\n");
}

static void usage(const char *called_as) {
  printf(CYAN "clicalc %s called.\n"
              "Usage: clicalc <expression> [var=val ...] [--algo NAME]\n"
              "\n"
              "  <expression>     arithmetic, or an equation system like "
              "\"x+y=10,x-y=2\"\n"
              "  var=val          pin a variable to a value; it stops being an "
              "unknown\n"
              "  --algo NAME      pick the solver (default: auto)\n"
              "  --algo-list      list solvers\n"
              "  --fn-list        list functions, constants and operators\n"
              "  -h, --help       this text\n"
              "  -v, --version    version\n"
              "\n"
              "Examples:\n"
              "  clicalc \"2 + 3 * 4\"\n"
              "  clicalc \"sqrt(2) * pi\"\n"
              "  clicalc \"2*x + y = 26, x - y = 2\"\n"
              "  clicalc \"2 * x + y ** 2 = 26\" y=4\n"
              "  clicalc \"x ** 2 = 16\" --algo bisect\n" RESET,
         called_as);
}

int main(int argc, char *argv[]) {
  __e();

  const char *expr = NULL;
  const Algo *algo = find_algo("auto");
  int known_var[256] = {0};
  const char *assigns[64];
  int assign_count = 0;

  if (argc == 1) {
    fprintf(stderr,
            RED "No arguments given! Call --help/-h for usage.\n" RESET);
    return 1;
  }

  for (int i = 1; i < argc; i++) {
    const char *a = argv[i];

    if (strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0) {
      usage(a);
      return 0;
    }
    if (strcmp(a, "--version") == 0 || strcmp(a, "-v") == 0) {
      printf(CYAN "clicalc v1.5.0\n" RESET);
      return 0;
    }
    if (strcmp(a, "--algo-list") == 0) {
      list_algos();
      return 0;
    }
    if (strcmp(a, "--fn-list") == 0 || strcmp(a, "--func-list") == 0) {
      list_funcs();
      return 0;
    }
    if (strcmp(a, "--algo") == 0) {
      if (i + 1 >= argc) {
        fprintf(stderr, RED "--algo needs a name. Try --algo-list.\n" RESET);
        return 1;
      }
      algo = find_algo(argv[++i]);
      if (!algo) {
        fprintf(stderr, RED "Unknown algorithm '%s'. Try --algo-list.\n" RESET,
                argv[i]);
        return 1;
      }
      continue;
    }
    if (a[0] == '-' && isalpha((unsigned char)a[1]) && strchr(a, '=') == NULL &&
        expr != NULL) {
      fprintf(stderr, RED "Unknown option '%s'. Call --help for usage.\n" RESET,
              a);
      return 1;
    }
    if (expr == NULL)
      expr = a;
    else if (assign_count < 64)
      assigns[assign_count++] = a;
  }

  if (expr == NULL) {
    fprintf(stderr,
            RED "No expression given! Call --help/-h for usage.\n" RESET);
    return 1;
  }

  for (int i = 0; i < assign_count; i++) {
    char v;
    double vv;
    if (sscanf(assigns[i], " %c = %lf", &v, &vv) == 2 &&
        isalpha((unsigned char)v)) {
      set_var_val(v, vv);
      known_var[(unsigned char)v] = 1;
    } else {
      fprintf(stderr,
              YELLOW "Ignoring argument '%s' (expected var=value)\n" RESET,
              assigns[i]);
    }
  }

  /* an equation needs a bare '=' and no ';' (a ';' means a statement list) */
  int is_equation = (find_eq(expr) != NULL) && strchr(expr, ';') == NULL;

  if (!is_equation) {
    printf(GREEN);
    print_num(eval_str(expr));
    printf("\n" RESET);
    return 0;
  }

  char *eqs[MAX_EQS];
  int num_eqs = split_eqs(expr, eqs, MAX_EQS);

  char var_map[MAX_VARS];
  int num_vars = collect_unknowns(expr, known_var, var_map);

  /* nothing to solve for: just check whether the statement is true */
  if (num_vars == 0) {
    double worst = residual(num_eqs, eqs);
    printf(GREEN "%s\n" RESET, worst < RESID_TOL ? "true" : "false");
    for (int i = 0; i < num_eqs; i++)
      free(eqs[i]);
    return 0;
  }

  double sol[MAX_VARS];
  int rc = SOLVE_OK;
  const char *used = algo->name;
  int fell_back = 0;

  if (algo->kind == K_ROOT) {
    if (num_vars != 1 || num_eqs != 1)
      die("%s solves one equation in one unknown; got %d equation%s and %d "
          "unknown%s",
          algo->name, num_eqs, num_eqs == 1 ? "" : "s", num_vars,
          num_vars == 1 ? "" : "s");

    const char *r;
    char *l = left_of(eqs[0], &r);
    if (!l)
      die("malformed equation");
    g_left = l;
    g_right = r;
    g_unknown = var_map[0];

    if (strcmp(algo->name, "newton") == 0)
      rc = root_newton(&sol[0]);
    else if (strcmp(algo->name, "secant") == 0)
      rc = root_secant(&sol[0]);
    else
      rc = root_bisect(&sol[0]);

    if (rc != SOLVE_OK) {
      fprintf(stderr,
              RED "%s did not converge. Try --algo bisect, or check the "
                  "equation has a real root.\n" RESET,
              algo->name);
      free(l);
      for (int i = 0; i < num_eqs; i++)
        free(eqs[i]);
      return 1;
    }
    free(l);
  } else {
    if (num_eqs != num_vars) {
      fprintf(stderr, RED "%d unknown%s (", num_vars, num_vars == 1 ? "" : "s");
      for (int i = 0; i < num_vars; i++)
        fprintf(stderr, "%c%s", var_map[i], i + 1 < num_vars ? ", " : "");
      fprintf(stderr,
              ") but %d equation%s. Separate equations with ',' "
              "or pass known values as extra arguments (e.g. y=4).\n" RESET,
              num_eqs, num_eqs == 1 ? "" : "s");
      for (int i = 0; i < num_eqs; i++)
        free(eqs[i]);
      return 1;
    }

    /* sample each equation to recover its coefficients */
    double A[MAX_VARS][MAX_VARS + 1];
    for (int e = 0; e < num_eqs; e++) {
      const char *r;
      char *l = left_of(eqs[e], &r);
      if (!l)
        die("equation %d has no '='", e + 1);

      for (int j = 0; j < num_vars; j++)
        set_var_val(var_map[j], 0.0);
      const char *pl = l, *pr = r;
      double b = parse_statements(&pr) - parse_statements(&pl);
      A[e][num_vars] = b;

      for (int v = 0; v < num_vars; v++) {
        for (int j = 0; j < num_vars; j++)
          set_var_val(var_map[j], j == v ? 1.0 : 0.0);
        const char *ql = l, *qr = r;
        A[e][v] = (parse_statements(&ql) - parse_statements(&qr)) + b;
      }
      free(l);
    }

    const char *pick = (algo->kind == K_AUTO) ? "gauss" : algo->name;
    if (strcmp(pick, "gauss") == 0)
      rc = lin_gauss(num_vars, A, sol);
    else if (strcmp(pick, "gauss-jordan") == 0)
      rc = lin_gauss_jordan(num_vars, A, sol);
    else if (strcmp(pick, "lu") == 0)
      rc = lin_lu(num_vars, A, sol);
    else if (strcmp(pick, "cramer") == 0)
      rc = lin_cramer(num_vars, A, sol);
    else if (strcmp(pick, "jacobi") == 0)
      rc = lin_iterative(num_vars, A, sol, 0);
    else
      rc = lin_iterative(num_vars, A, sol, 1);
    used = pick;

    if (rc == SOLVE_DIVERGED) {
      fprintf(stderr,
              RED "%s did not converge; the system is probably not diagonally "
                  "dominant. Try --algo gauss.\n" RESET,
              pick);
      for (int i = 0; i < num_eqs; i++)
        free(eqs[i]);
      return 1;
    }
    if (rc == SOLVE_SINGULAR) {
      fprintf(stderr, RED "System has no unique solution\n" RESET);
      for (int i = 0; i < num_eqs; i++)
        free(eqs[i]);
      return 1;
    }

    /* the coefficients above assume linearity; verify, and rescue if we can */
    for (int i = 0; i < num_vars; i++)
      set_var_val(var_map[i], sol[i]);
    if (residual(num_eqs, eqs) > RESID_TOL) {
      if (algo->kind == K_AUTO && num_vars == 1 && num_eqs == 1) {
        const char *r;
        char *l = left_of(eqs[0], &r);
        g_left = l;
        g_right = r;
        g_unknown = var_map[0];
        rc = root_newton(&sol[0]);
        if (rc != SOLVE_OK)
          rc = root_secant(&sol[0]);
        if (rc != SOLVE_OK)
          rc = root_bisect(&sol[0]);
        free(l);
        used = "newton";
        fell_back = 1;
        if (rc != SOLVE_OK) {
          fprintf(stderr, RED "Nonlinear equation and no root found. Try "
                              "--algo bisect.\n" RESET);
          for (int i = 0; i < num_eqs; i++)
            free(eqs[i]);
          return 1;
        }
        for (int i = 0; i < num_vars; i++)
          set_var_val(var_map[i], sol[i]);
      } else {
        fprintf(
            stderr,
            RED
            "Equations are not linear in the unknowns; '%s' cannot solve them. "
            "With a single unknown try --algo newton or --algo bisect.\n" RESET,
            pick);
        for (int i = 0; i < num_eqs; i++)
          free(eqs[i]);
        return 1;
      }
    }
  }

  for (int i = 0; i < num_vars; i++) {
    set_var_val(var_map[i], sol[i]);
    printf(GREEN "%c = ", var_map[i]);
    print_num(sol[i]);
    printf("\n" RESET);
  }
  if (fell_back)
    fprintf(stderr, YELLOW "(nonlinear; solved with %s)\n" RESET, used);

  for (int i = 0; i < num_eqs; i++)
    free(eqs[i]);
  return 0;
}
