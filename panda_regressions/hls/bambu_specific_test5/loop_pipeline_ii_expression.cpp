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

#if defined(LP_LOOP_CONSTANT_EVALUATED)
/* 3 in a constant expression, 2 when it is only folded */
constexpr int evaluated_ii()
{
   return __builtin_is_constant_evaluated() ? 3 : 2;
}
#endif

/* const_object.reuse_factor has a known value, but it is not a constant expression */
struct object_config
{
   int reuse_factor;
};
const object_config const_object{3};

/* The same for a static member of a class template: nothing else uses the value of the object */
template <class T>
struct object_holder
{
   static const object_config object;
};
template <class T>
const object_config object_holder<T>::object{3};

enum class scoped_config : int
{
   reuse_factor = 3
};

template <class T>
constexpr int size_of = sizeof(T);

#if defined(LP_LOOP_CONSTEVAL)
/* C++20: only a constant expression may call it */
consteval int immediate_ii(int k)
{
   return k + 2;
}
#endif

#if defined(LP_LOOP_NAMESPACE_LAMBDA)
/* Loop form in a lambda that is not in the body of a function */
auto namespace_kernel = [](const int in[N], int a, int n) {
   int acc = 0;
   for(int i = 0; i < n; ++i)
   {
#pragma HLS pipeline II = K1 + 2
      acc += in[i] * a + 3;
   }
   return acc;
};
#endif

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
#elif defined(LP_LOOP_UNSIGNED)
      /* a value above the signed 64-bit range: an error that names it as it is */
#pragma HLS pipeline II = ~0ULL
#elif defined(LP_LOOP_WIDE)
      /* a value above 64 bits (-m64): out of range, not a non-constant */
#pragma HLS pipeline II = (__int128)1 << 64
#elif defined(LP_LOOP_CONSTANT_EVALUATED)
#pragma HLS pipeline II = evaluated_ii()
#elif defined(LP_LOOP_CONST_OBJECT)
#pragma HLS pipeline II = const_object.reuse_factor
#elif defined(LP_LOOP_CONST_OBJECT_TEMPLATE)
#pragma HLS pipeline II = object_holder<CONFIG_T>::object.reuse_factor
#elif defined(LP_LOOP_CONSTEVAL)
#pragma HLS pipeline II = immediate_ii(K1)
#elif defined(LP_LOOP_SCOPED_ENUM)
#pragma HLS pipeline II = scoped_config::reuse_factor
#elif defined(LP_LOOP_OVERFLOW)
      /* 3 only if the signed overflow wraps: an error */
#pragma HLS pipeline II = 2147483647 + 2147483647 + 5
#elif defined(LP_LOOP_LARGE_SHIFT)
      /* a shift by 32 bits in lp_kernel<config3, 1>: an error */
#pragma HLS pipeline II = 2u << (K + 31)
#elif defined(LP_LOOP_LARGE_SHIFT_CONST_OBJECT)
      /* the same, when the count is not a constant expression: a shift by 33 bits */
#pragma HLS pipeline II = 2u << (const_object.reuse_factor * 11)
#elif defined(LP_LOOP_LARGE_SHIFT_BUILTIN)
      /* clang 16 and older do not report the shift by 32 bits in the operand of this conditional: an error */
#pragma HLS pipeline II = __builtin_constant_p(K) ? (2u << (K + 31)) + 3 : 5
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
#elif defined(LP_FN_TEMPLATE_ID_OFF)
   /* the '>' that closes the template arguments ends the value, so off is an attribute */
#pragma HLS pipeline II = size_of<int> off
#elif defined(LP_FN_COMPARISONS)
   /* '<' and '>' are comparisons, so off is an operand */
   constexpr int off = 2;
#pragma HLS pipeline II = K < 3 && 3 > off ? 2 : 3
#elif defined(LP_FN_LARGE_SHIFT)
   /* a shift by 32 bits in fp_kernel<config2, 1>: an error */
#pragma HLS pipeline II = 1u << (K + 31)
#elif defined(LP_FN_LARGEST_SHIFT)
   /* a shift by 31 bits is valid: the II is 2147483648, and only the scheduler rejects it */
#pragma HLS pipeline II = 1u << (K + 30)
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

#if defined(LP_FN_MEMBER) || defined(LP_FN_BEFORE_MEMBER)
/* Function form in a member function defined in its class: in the body, or before the declaration (an error) */
struct member_kernel
{
#if defined(LP_FN_BEFORE_MEMBER)
#pragma HLS pipeline II = K1 + 1
#endif
   __attribute__((noinline)) int run(const int in[CHUNK], int a, int n) const
   {
#if defined(LP_FN_MEMBER)
#pragma HLS pipeline II = K1 + 1
#endif
      int acc = 0;
      for(int i = 0; i < CHUNK; ++i)
      {
         acc += i < n ? in[i] * a + 3 : 0;
      }
      return acc;
   }
};
#endif

#if defined(LP_FN_MEMBER_TEMPLATE)
/* Function form in a member function template defined in its class */
struct member_template_kernel
{
   template <class CONFIG_T>
   __attribute__((noinline)) int run(const int in[CHUNK], int a, int n) const
   {
#pragma HLS pipeline II = CONFIG_T::reuse_factor
      int acc = 0;
      for(int i = 0; i < CHUNK; ++i)
      {
         acc += i < n ? in[i] * a + 3 : 0;
      }
      return acc;
   }
};
#endif

extern "C" int lp_sum(const int in[N], int a, int n)
{
#if defined(LP_FN_TEMPLATE) || defined(LP_FN_TEMPLATE_CALL) || defined(LP_FN_STYLE) || defined(LP_FN_NEGATIVE) ||      \
    defined(LP_FN_PLAIN) || defined(LP_FN_TEMPLATE_ID_OFF) || defined(LP_FN_MEMBER) || defined(LP_FN_BEFORE_MEMBER) || \
    defined(LP_FN_COMPARISONS) || defined(LP_FN_LARGE_SHIFT) || defined(LP_FN_LARGEST_SHIFT) ||                        \
    defined(LP_FN_MEMBER_TEMPLATE)
   int acc = 0;
   for(int j = 0; j < N; j += CHUNK)
   {
#if defined(LP_FN_PLAIN)
      acc += fp_plain(in + j, a, n - j);
#elif defined(LP_FN_MEMBER) || defined(LP_FN_BEFORE_MEMBER)
      acc += member_kernel().run(in + j, a, n - j);
#elif defined(LP_FN_MEMBER_TEMPLATE)
      acc += member_template_kernel().run<config2>(in + j, a, n - j);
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
#elif defined(LP_LOOP_NAMESPACE_LAMBDA)
   return namespace_kernel(in, a, n);
#elif defined(LP_LOOP_COMMA)
   /* two values: an error */
   int acc = 0;
   for(int i = 0; i < n; ++i)
#pragma HLS pipeline II = 2, 3
      acc += in[i] * a + 3;
   return acc;
#elif defined(LP_LOOP_GENERIC_LAMBDA) || defined(LP_LOOP_GENERIC_LAMBDA_CONST_OBJECT)
   /* The II is known only in the instantiation of the lambda */
   const auto kernel = [=](auto config) -> int {
      const object_config local_object{decltype(config)::reuse_factor};
      int acc = 0;
      for(int i = 0; i < n; ++i)
      {
#if defined(LP_LOOP_GENERIC_LAMBDA)
#pragma HLS pipeline II = decltype(config)::reuse_factor
#else
#pragma HLS pipeline II = local_object.reuse_factor
#endif
         acc += in[i] * a + 3;
      }
      return acc;
   };
   return kernel(config3());
#else
   return lp_kernel<config3, 1>(in, a, n);
#endif
}
