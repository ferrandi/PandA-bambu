/*
 *
 *        _/_/_/    _/_/   _/    _/ _/_/_/    _/_/
 *       _/   _/ _/    _/ _/_/  _/ _/   _/ _/    _/
 *      _/_/_/  _/_/_/_/ _/  _/_/ _/   _/ _/_/_/_/
 *     _/      _/    _/ _/    _/ _/   _/ _/    _/
 *    _/      _/    _/ _/    _/ _/_/_/  _/    _/
 *
 *  ***********************************************
 *                   PandA Project
 *   URL: https://github.com/ferrandi/PandA-bambu
 *            Politecnico di Milano - DEIB
 *             System Architectures Group
 *  ***********************************************
 *   Copyright (C) 2026 Politecnico di Milano
 *
 * Part of the PandA Project, under the Apache License v2.0 with LLVM Exceptions.
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 *
 */
/**
 * @file RangeAnalysisMeet.cpp
 * @brief Unit tests for the meet operators of the range analysis.
 *
 * @author Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
 *
 */

#include "APInt.hpp"
#include "Meet.hpp"
#include "OpNode.hpp"
#include "Range.hpp"
#include "VarNode.hpp"
#include "ir_node.hpp"

#include <boost/test/unit_test.hpp>

#include <memory>
#include <ostream>
#include <string>
#include <vector>

namespace
{
   /// An operation whose evaluation is a given range.
   class ConstantEvalOp : public OpNode
   {
    public:
      ConstantEvalOp(VarNode* _sink, const Range& value) : OpNode(_sink, nullptr), result(value)
      {
      }

      Range eval() const override
      {
         return result;
      }

      std::vector<VarNode*> getSources() const override
      {
         return {};
      }

      void replaceSource(const VarNode*, VarNode*) override
      {
      }

      std::string getName() const override
      {
         return "constant_eval";
      }

      void print(std::ostream& OS) const override
      {
         OS << getName();
      }

      OpNodeType getValueId() const override
      {
         return OpNodeType_Unary;
      }

    private:
      const Range result;
   };

   std::shared_ptr<ssa_node> make_i32_variable()
   {
      auto type = std::make_shared<integer_ty_node>(1);
      type->bitsize = type->bitsizealloc = type->algn = 32;
      auto value = std::make_shared<ssa_node>(2);
      value->type = type;
      return value;
   }
} // namespace

// The induction variable of `for(k = 159; k != 0; k -= 3)`: after the widening the exit test only excludes 0 and the
// decrement only excludes -3. Narrowing the two anti-ranges must not build an anti-range with inverted bounds: it
// would be normalized to the regular [-2, -1], which holds none of the values of k, and the narrowing would then grow
// it again by 3 at each round, for about 2^31 / 3 rounds.
BOOST_AUTO_TEST_CASE(range_meet_narrow_anti_ranges_keep_ordered_bounds)
{
   const auto value = make_i32_variable();
   VarNode sink(value, 0, 0);
   sink.setRange(Range(Anti, 32, 0, 0));
   ConstantEvalOp op(&sink, Range(Anti, 32, -3, -3));
   const std::vector<APInt> constants{APInt(-3), APInt(0), APInt(159)};

   Meet::narrow(&op, constants);

   const auto& narrowed = sink.getRange();
   BOOST_TEST_CONTEXT("narrowed range " << narrowed.ToString())
   {
      BOOST_CHECK(narrowed.isAnti());
      BOOST_CHECK(narrowed.isSameRange(Range(Anti, 32, 0, 0)));
      // A second round finds nothing to change: the narrowing is at its fixed point.
      BOOST_CHECK(!Meet::narrow(&op, constants));
   }
}

// The symmetric case: the new hole lies above the old one.
BOOST_AUTO_TEST_CASE(range_meet_narrow_anti_ranges_keep_ordered_bounds_upper)
{
   const auto value = make_i32_variable();
   VarNode sink(value, 0, 0);
   sink.setRange(Range(Anti, 32, 0, 0));
   ConstantEvalOp op(&sink, Range(Anti, 32, 3, 3));
   const std::vector<APInt> constants{APInt(0), APInt(3), APInt(159)};

   Meet::narrow(&op, constants);

   const auto& narrowed = sink.getRange();
   BOOST_TEST_CONTEXT("narrowed range " << narrowed.ToString())
   {
      BOOST_CHECK(narrowed.isAnti());
      BOOST_CHECK(narrowed.isSameRange(Range(Anti, 32, 0, 0)));
      BOOST_CHECK(!Meet::narrow(&op, constants));
   }
}

// No constant falls in the new hole [4, 6], so no hole can be snapped to the constants. The old hole [0, 10] still
// holds: the narrowing must keep it instead of returning the full range.
BOOST_AUTO_TEST_CASE(range_meet_narrow_anti_ranges_keep_old_hole_without_constants)
{
   const auto value = make_i32_variable();
   VarNode sink(value, 0, 0);
   sink.setRange(Range(Anti, 32, 0, 10));
   ConstantEvalOp op(&sink, Range(Anti, 32, 4, 6));
   const std::vector<APInt> constants{APInt(-3), APInt(0), APInt(159)};

   Meet::narrow(&op, constants);

   const auto& narrowed = sink.getRange();
   BOOST_TEST_CONTEXT("narrowed range " << narrowed.ToString())
   {
      BOOST_CHECK(narrowed.isAnti());
      BOOST_CHECK(narrowed.isSameRange(Range(Anti, 32, 0, 10)));
      BOOST_CHECK(!Meet::narrow(&op, constants));
   }
}
