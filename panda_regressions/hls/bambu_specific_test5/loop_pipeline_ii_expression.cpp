/* #pragma HLS pipeline II=<integer constant expression>, in the loop form and in the function form. In a function
 * template the expression may depend on the template parameters (CONFIG_T::reuse_factor, 2*K): it is evaluated in
 * each instantiation. The variant is selected with --extra-cc-options=-DLP_<variant>.
 * Testbench: tb_loop_pipeline_sum.cpp. */
#define N 32

struct config3
{
   static const unsigned reuse_factor = 3;
};

struct config2
{
   static const unsigned reuse_factor = 2;
};

constexpr int K1 = 1;

/* Templates that are instantiated only when their value is needed */
template <int A, int B>
struct sum_of
{
   static constexpr int value = A + B;
};

template <class T>
constexpr T half(T x)
{
   return x / 2;
}

/* Loop form in a function template */
template <class CONFIG_T, int K>
int lp_kernel(const int in[N], int a, int n)
{
   int acc = 0;
   for(int i = 0; i < n; ++i)
   {
#if defined(LP_LOOP_TEMPLATE)
#pragma HLS PIPELINE II=CONFIG_T::reuse_factor
#elif defined(LP_LOOP_TEMPLATE_MUL)
#pragma HLS pipeline II = 2 * K
#elif defined(LP_LOOP_TEMPLATE_MEMBER)
#pragma HLS pipeline II = sum_of<K, 1>::value
#elif defined(LP_LOOP_TEMPLATE_CALL)
#pragma HLS pipeline II = half(K + 5)
#elif defined(LP_LOOP_NEGATIVE)
      /* -1 in lp_kernel<config3, 1>: an error */
#pragma HLS pipeline II = K - 2
#elif defined(LP_LOOP_NOT_CONSTANT)
      /* not a constant: an error */
#pragma HLS pipeline II = n
#endif
      acc += in[i] * a + 3;
   }
   return acc;
}

/* Function form: a kernel pipelined as a whole, for CHUNK elements, called for each chunk of the input. Its loop has a
 * constant trip count, so that it is fully unrolled, and it is not inlined, so that it stays a pipelined function. */
#define CHUNK 4

template <class CONFIG_T, int K>
__attribute__((noinline)) int fp_kernel(const int in[CHUNK], int a, int n)
{
#if defined(LP_FN_TEMPLATE)
#pragma HLS PIPELINE II=CONFIG_T::reuse_factor
#elif defined(LP_FN_TEMPLATE_CALL)
#pragma HLS pipeline II = half(sum_of<K, 3>::value)
#elif defined(LP_FN_STYLE)
   /* the value ends before style */
#pragma HLS pipeline II = int{K + 1} style = frp
#elif defined(LP_FN_NEGATIVE)
   /* -1 in fp_kernel<config2, 1>: an error */
#pragma HLS pipeline II = K - 2
#endif
   int acc = 0;
   for(int i = 0; i < CHUNK; ++i)
   {
      acc += i < n ? in[i] * a + 3 : 0;
   }
   return acc;
}

/* Function form in a plain function */
extern "C" __attribute__((noinline)) int fp_plain(const int in[CHUNK], int a, int n)
{
#pragma HLS pipeline II = K1 + 1
   int acc = 0;
   for(int i = 0; i < CHUNK; ++i)
   {
      acc += i < n ? in[i] * a + 3 : 0;
   }
   return acc;
}

extern "C" int lp_sum(const int in[N], int a, int n)
{
#if defined(LP_FN_TEMPLATE) || defined(LP_FN_TEMPLATE_CALL) || defined(LP_FN_STYLE) || defined(LP_FN_NEGATIVE) || defined(LP_FN_PLAIN)
   int acc = 0;
   for(int j = 0; j < N; j += CHUNK)
   {
#if defined(LP_FN_PLAIN)
      acc += fp_plain(in + j, a, n - j);
#else
      acc += fp_kernel<config2, 1>(in + j, a, n - j);
#endif
   }
   return acc;
#elif defined(LP_LOOP_PLAIN)
   /* Loop form in a plain function, unbraced loop body */
   int acc = 0;
   for(int i = 0; i < n; ++i)
#pragma HLS pipeline II = (K1 * 2)
      acc += in[i] * a + 3;
   return acc;
#elif defined(LP_LOOP_COMMA)
   /* two values: an error */
   int acc = 0;
   for(int i = 0; i < n; ++i)
#pragma HLS pipeline II = 2, 3
      acc += in[i] * a + 3;
   return acc;
#elif defined(LP_LOOP_GENERIC_LAMBDA)
   /* The II is known only in the instantiation of the lambda */
   const auto kernel = [=](auto config) -> int {
      int acc = 0;
      for(int i = 0; i < n; ++i)
      {
#pragma HLS pipeline II = decltype(config)::reuse_factor
         acc += in[i] * a + 3;
      }
      return acc;
   };
   return kernel(config3());
#else
   return lp_kernel<config3, 1>(in, a, n);
#endif
}
