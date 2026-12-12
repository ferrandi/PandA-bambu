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
 *   Copyright (C) 2018-2026 Politecnico di Milano
 *
 * Part of the PandA Project, under the Apache License v2.0 with LLVM Exceptions.
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 *
 */
/**
 * @file plugin_ASTAnalyzer.cpp
 * @brief Plugin analyzing the Clang AST retrieving useful information for PandA
 *
 * @author Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
 * @author Michele Fiorito <michele.fiorito@polimi.it>
 *
 */
#ifndef NDEBUG
#define NDEBUG
#endif
#include "plugin_includes.hpp"

#include <clang/AST/AST.h>
#include <clang/AST/ASTConsumer.h>
#include <clang/AST/ASTContext.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/GlobalDecl.h>
#include <clang/AST/Mangle.h>
#include <clang/AST/RecordLayout.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <clang/AST/Type.h>
#if PANDA_LLVM_CLANG_MAJOR >= 11
#include <clang/Analysis/CallGraph.h>
#endif
#include <clang/Frontend/CompilerInstance.h>
#include <clang/Frontend/FrontendPluginRegistry.h>
#include <clang/Lex/LexDiagnostic.h>
#include <clang/Lex/Lexer.h>
#include <clang/Lex/Preprocessor.h>
#include <clang/Lex/Token.h>
#include <clang/Parse/Parser.h>
#include <clang/Sema/Scope.h>
#include <clang/Sema/Sema.h>
#include <llvm/Support/raw_ostream.h>

#include <pugixml.hpp>

#include "bounded_decimal.hpp"
#include "axi_interface_profile.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <fstream>
#include <list>
#include <limits>
#include <map>
#include <memory>
#include <regex>
#include <set>
#include <string>
#include <vector>

#define REWRITE_REGEX

#define THIS_PARAM_NAME "this"

#if PANDA_LLVM_CLANG_MAJOR > 9
#define make_unique std::make_unique
#else
#define make_unique llvm::make_unique
#endif

using namespace llvm;
using namespace clang;

static inline __attribute__((always_inline)) bool iequals(const char* a, const char* b)
{
   return strcasecmp(a, b) == 0;
}

static inline __attribute__((always_inline)) bool iequals(const std::string& a, const char* b)
{
   return iequals(a.c_str(), b);
}

// static inline __attribute__((always_inline)) bool iequals(const std::string& a, const std::string& b)
// {
//    return iequals(a.c_str(), b.c_str());
// }

static inline __attribute__((always_inline)) std::string to_lower(const std::string& str)
{
   std::string s;
   s.reserve(str.size());
   std::transform(str.begin(), str.end(), std::back_inserter(s), [](unsigned char c) { return std::tolower(c); });
   return s;
}

struct key_loc_t
{
   std::string id;
   SourceLocation loc;

   key_loc_t(const std::string& _id, const SourceLocation& _loc) : id(_id), loc(_loc)
   {
   }
};

struct key_loc_cmp
{
   bool operator()(const key_loc_t& a, const key_loc_t& b) const
   {
      return strcasecmp(a.id.c_str(), b.id.c_str()) < 0;
   }
};
typedef std::map<key_loc_t, std::string, key_loc_cmp> attr_map_t;

pugi::xml_node& operator<<(pugi::xml_node& _n, const attr_map_t& _m)
{
   for(auto& p : _m)
   {
      _n.append_attribute(p.first.id.c_str()).set_value(p.second.c_str());
   }
   return _n;
}

const pugi::xml_node& operator>>(const pugi::xml_node& _n, attr_map_t& _m)
{
   for(auto& attr : _n.attributes())
   {
      _m.emplace(key_loc_t(attr.name(), SourceLocation()), attr.value());
   }
   return _n;
}

static void attr_map_set_union(attr_map_t& a, const attr_map_t& b)
{
   key_loc_cmp comp{};
   auto first1 = a.begin(), last1 = a.end();
   auto first2 = b.begin(), last2 = b.end();
   auto d_first = std::inserter(a, a.end());
   for(; first1 != last1; ++d_first)
   {
      if(first2 == last2)
         return;

      if(comp(first2->first, first1->first))
         *d_first = *first2++;
      else
      {
         *d_first = *first1;
         if(!comp(first1->first, first2->first))
            ++first2;
         ++first1;
      }
   }
   std::copy(first2, last2, d_first);
}

typedef std::map<std::string, attr_map_t> key_attr_map_t;

static void key_attr_map_set_union(std::map<std::string, attr_map_t>& a, const std::map<std::string, attr_map_t>& b)
{
   auto first1 = a.begin(), last1 = a.end();
   auto first2 = b.begin(), last2 = b.end();
   auto d_first = std::inserter(a, a.end());
   for(; first1 != last1; ++d_first)
   {
      if(first2 == last2)
         return;

      if(first2->first < first1->first)
         *d_first = *first2++;
      else
      {
         // *d_first = *first1;
         if(!(first1->first < first2->first))
         {
            attr_map_set_union(first1->second, first2->second);
            ++first2;
         }
         ++first1;
      }
   }
   std::copy(first2, last2, d_first);
}

struct __interface_attr
{
   std::map<std::string, attr_map_t> bundles;
   std::map<std::string, attr_map_t> parameters;

   __interface_attr& operator=(const __interface_attr& other)
   {
      key_attr_map_set_union(bundles, other.bundles);
      key_attr_map_set_union(parameters, other.parameters);
      return *this;
   }
};
typedef __interface_attr interface_attr_t;

pugi::xml_node& operator<<(pugi::xml_node& _n, const interface_attr_t& _m)
{
   auto ifaces = _n.append_child("bundles");
   for(auto& p : _m.bundles)
   {
      auto iface = ifaces.append_child("bundle");
      iface << p.second;
   }
   auto parms = _n.append_child("parameters");
   for(auto& p : _m.parameters)
   {
      auto parm = parms.append_child("parameter");
      parm << p.second;
   }
   return _n;
}

const pugi::xml_node& operator>>(const pugi::xml_node& _n, interface_attr_t& _m)
{
   pugi::xml_node c;
   if((c = _n.child("bundles")))
   {
      for(auto& i : c)
      {
         std::string bundleName = i.attribute("name").value();
         i >> _m.bundles[bundleName];
      }
   }
   if((c = _n.child("parameters")))
   {
      for(auto& p : c)
      {
         std::string parmPort = p.attribute("port").value();
         p >> _m.parameters[parmPort];
      }
   }
   return _n;
}

struct __func_attr
{
   attr_map_t attrs;
   interface_attr_t ifaces;

   __func_attr& operator=(const __func_attr& other)
   {
      attr_map_set_union(attrs, other.attrs);
      ifaces = other.ifaces;
      return *this;
   }
};
typedef __func_attr func_attr_t;

pugi::xml_node& operator<<(pugi::xml_node& _n, const func_attr_t& _m)
{
   return _n << _m.attrs << _m.ifaces;
}

const pugi::xml_node& operator>>(const pugi::xml_node& _n, func_attr_t& _m)
{
   _n >> _m.attrs;
   _n >> _m.ifaces;
   return _n;
}

struct pragma_line_t
{
 public:
   // Preprocessor reference
   Preprocessor* PP;
   // Pragma begin location
   SourceLocation pragmaLoc;
   // Pragma class identifier
   std::string id;
   // Pragma class identifier location
   SourceLocation loc;
   // Pragma attributes
   attr_map_t attrs;
   // Keep every occurrence of the AXI profile attributes. The ordinary
   // attribute map is intentionally keyed by name and therefore only keeps
   // the last spelling of a duplicate; O/D need occurrence-level validation.
   std::vector<std::pair<key_loc_t, std::string>> axi_profile_attrs;

   pragma_line_t(Preprocessor* _PP, const SourceLocation& _pragmaLoc, const std::string& _id,
                 const SourceLocation& _loc)
       : PP(_PP), pragmaLoc(_pragmaLoc), id(_id), loc(_loc)
   {
   }
};

enum ParseAction
{
   ParseAction_None = 0,
   ParseAction_Analyze = 1,
   ParseAction_Optimize = 2,
};

#define DEBUG_TYPE "hls-pragmas"

static void Report(DiagnosticsEngine& D, const SourceLocation& loc, DiagnosticsEngine::Level level, StringRef msg)
{
   D.Report(loc, D.getCustomDiagID(level, "%0")).AddString(msg);
}

static void ReportDuplicate(DiagnosticsEngine& D, const SourceLocation& loc, const SourceLocation& prev, StringRef msg)
{
   Report(D, loc, DiagnosticsEngine::Error, "");
   Report(D, prev, DiagnosticsEngine::Remark, "Previously defined here");
}

static std::string MangledName(MangleContext* MC, NamedDecl* D)
{
   if(!MC->shouldMangleDeclName(D))
   {
      return D->getDeclName().getAsString();
   }
   std::string fsym;
   raw_string_ostream ss(fsym);
   if(auto CD = dyn_cast<CXXConstructorDecl>(D))
   {
#if PANDA_LLVM_CLANG_MAJOR > 10
      MC->mangleName(GlobalDecl(CD, CXXCtorType::Ctor_Complete), ss);
#else
      MC->mangleCXXCtor(CD, CXXCtorType::Ctor_Complete, ss);
#endif
   }
   else if(auto CD = dyn_cast<CXXDestructorDecl>(D))
   {
#if PANDA_LLVM_CLANG_MAJOR > 10
      MC->mangleName(GlobalDecl(CD, CXXDtorType::Dtor_Complete), ss);
#else
      MC->mangleCXXDtor(CD, CXXDtorType::Dtor_Complete, ss);
#endif
   }
   else if(MC->shouldMangleCXXName(D))
   {
      MC->mangleCXXName(D, ss);
   }
   else
   {
      MC->mangleName(D, ss);
   }
   ss.flush();
   return fsym;
}

static func_attr_t& GetFuncAttr(std::map<std::string, func_attr_t>& funcAttrs, MangleContext* MC, FunctionDecl* FD)
{
   const auto funcSymbol = MangledName(MC, FD);
   auto funcIt = funcAttrs.find(funcSymbol);
   if(funcIt == funcAttrs.end())
   {
      funcIt = funcAttrs.emplace(funcSymbol, func_attr_t()).first;
      funcIt->second.attrs.emplace(key_loc_t("symbol", FD->getLocation()), funcSymbol);
      funcIt->second.attrs.emplace(key_loc_t("name", FD->getLocation()), FD->getQualifiedNameAsString());
   }
   return funcIt->second;
}

class HLSPragmaParser
{
 public:
   HLSPragmaParser() = default;

   virtual ~HLSPragmaParser() = default;

   /**
    * @brief Check pragma id matching and handle pragma
    * @return bool true on pragma id match, false else
    */
   virtual bool HandlePragma(Preprocessor& PP,
#if PANDA_LLVM_CLANG_MAJOR >= 9
                             PragmaIntroducer
#else
                             PragmaIntroducerKind
#endif
                                 Introducer,
                             Token& PragmaTok, Token& Tok)
   {
      return false;
   }
};

class HLSPragmaHandler : public PragmaHandler
{
 public:
   using HLSPragmaParserSet = std::map<std::string, std::shared_ptr<HLSPragmaParser>>;

 private:
   const HLSPragmaParserSet& _parsers;
   std::list<pragma_line_t>& _pragmas;

   inline void Report(Preprocessor& PP, const SourceLocation& loc, DiagnosticsEngine::Level level, StringRef msg) const
   {
      ::Report(PP.getDiagnostics(), loc, level, msg);
   }

 public:
   HLSPragmaHandler(StringRef name, const HLSPragmaParserSet& parsers, std::list<pragma_line_t>& pragmas)
       : PragmaHandler(name), _parsers(parsers), _pragmas(pragmas)
   {
   }

   void HandlePragma(Preprocessor& PP,
#if PANDA_LLVM_CLANG_MAJOR >= 9
                     PragmaIntroducer
#else
                     PragmaIntroducerKind
#endif
                         Introducer,
                     Token& pragmaTok) override
   {
      auto pragmaLoc = pragmaTok.getLocation();
      Token Tok{};

      PP.Lex(Tok);
      const auto pragma_class = to_lower(PP.getSpelling(Tok));
      const auto parser_it = _parsers.find(pragma_class);
      if(parser_it != _parsers.end())
      {
         if(parser_it->second->HandlePragma(PP, Introducer, pragmaTok, Tok))
         {
            return;
         }
         pragma_line_t p(&PP, pragmaLoc, pragma_class, Tok.getLocation());
         for(PP.Lex(Tok); Tok.isNot(tok::eod);)
         {
            if(Tok.isOneOf(tok::identifier, tok::raw_identifier, tok::kw_register))
            {
               auto& attr_val = p.attrs[key_loc_t(PP.getSpelling(Tok), Tok.getLocation())];
               attr_val = "";
               const auto attr_id = to_lower(PP.getSpelling(Tok));
               const auto is_axi_profile_attr = attr_id == "num_read_outstanding" || attr_id == "num_write_outstanding" ||
                                                attr_id == "read_fifo_depth" ||
                                                attr_id == "write_burst_outstanding" ||
                                                attr_id == "write_fifo_depth" || attr_id == "latency";
               const auto attr_loc = Tok.getLocation();

               PP.Lex(Tok);
               if(Tok.is(tok::equal))
               {
                  PP.Lex(Tok);
                  if(Tok.isOneOf(tok::identifier, tok::raw_identifier, tok::kw_true, tok::kw_false) ||
                     tok::isLiteral(Tok.getKind()))
                  {
                     attr_val = PP.getSpelling(Tok);
                     PP.Lex(Tok);
                     while(Tok.is(tok::comma))
                     {
                        PP.Lex(Tok);
                        if(Tok.isOneOf(tok::identifier, tok::raw_identifier, tok::kw_true, tok::kw_false) ||
                           tok::isLiteral(Tok.getKind()))
                        {
                           attr_val += "," + PP.getSpelling(Tok);
                           PP.Lex(Tok);
                        }
                        else
                        {
                           return Report(PP, Tok.getLocation(), DiagnosticsEngine::Error, "Unexpected token");
                        }
                     }
                     if(is_axi_profile_attr)
                     {
                        p.axi_profile_attrs.emplace_back(key_loc_t(attr_id, attr_loc), attr_val);
                     }
                     continue;
                  }
               }
               else if(Tok.isOneOf(tok::identifier, tok::raw_identifier, tok::eod))
               {
                  if(is_axi_profile_attr)
                  {
                     p.axi_profile_attrs.emplace_back(key_loc_t(attr_id, attr_loc), attr_val);
                  }
                  continue;
               }
            }
            return Report(PP, Tok.getLocation(), DiagnosticsEngine::Error, "Unexpected token");
         }
         LLVM_DEBUG(dbgs() << "Parsed pragma " << p.id << " (" << p.attrs.size() << ") "
                           << p.loc.printToString(PP.getSourceManager()) << "\n");
         _pragmas.push_back(std::move(p));
         return;
      }
      Report(PP, Tok.getLocation(), DiagnosticsEngine::Warning, "Unknown HLS pragma");
   }
};

class HLSPragmaAnalyzer
{
   DiagnosticsEngine& _D;
   MangleContext* _MC;

 protected:
   PrintingPolicy _PP;
   std::map<std::string, func_attr_t>& _func_attributes;

   inline void Report(const SourceLocation& loc, DiagnosticsEngine::Level level, StringRef msg) const
   {
      ::Report(_D, loc, level, msg);
   }

   inline void ReportError(const SourceLocation& loc, StringRef msg) const
   {
      ::Report(_D, loc, DiagnosticsEngine::Level::Error, msg);
   }

   inline void ReportDuplicate(const SourceLocation& loc, const SourceLocation& prev, StringRef msg) const
   {
      ::ReportDuplicate(_D, loc, prev, msg);
   }

   inline std::string MangledName(NamedDecl* FD) const
   {
      return ::MangledName(_MC, FD);
   }

   inline void ForwardAttr(func_attr_t& func_attr, attr_map_t::const_reference attr, const std::string& prefix) const
   {
      func_attr.attrs.emplace(key_loc_t(to_lower(prefix + attr.first.id), attr.first.loc), attr.second);
   }

   inline func_attr_t& GetFuncAttr(FunctionDecl* FD)
   {
      return ::GetFuncAttr(_func_attributes, _MC, FD);
   }

 public:
   HLSPragmaAnalyzer(ASTContext& ctx, PrintingPolicy& pp, std::map<std::string, func_attr_t>& func_attributes)
       : _D(ctx.getDiagnostics()), _MC(ctx.createMangleContext()), _PP(pp), _func_attributes(func_attributes)
   {
   }

   virtual ~HLSPragmaAnalyzer()
   {
      delete _MC;
   };

   /**
    * @brief Analyze pragma associated with given function declaration
    *
    * @param FD Function declaration
    * @param p Parsed pragma line
    */
   virtual void operator()(FunctionDecl* FD, const pragma_line_t& p)
   {
   }

   /**
    * @brief Return true if the analyzer can handle a pragma associated with a dependent function template pattern.
    */
   virtual bool allowDependentFunctionDecl() const
   {
      return false;
   }

   /**
    * @brief Called for each function declaration after all associated pragmas have been analyzed
    *
    * @param FD Function declaration
    */
   virtual void finalize(FunctionDecl* FD)
   {
   }
};

/**
 * @brief #pragma HLS pipeline [II=N] ...: function pipelining at function scope, loop pipelining inside a loop body.
 *
 * Design notes (documentation/loop_pipelining.md, "Implementation notes", has the full rationale):
 *
 * - The decision is taken in HandlePragma, while the preprocessor reads the pragma, because the loop form must inject
 *   tokens there. At that point the parser is one token ahead: it is consuming the token just before the pragma, so
 *   Sema's scope stack is the scope of that token. A '{' belongs to its block (right answer), a '}' or the ';'
 *   that ends an unbraced body still has the closing scopes on the stack (wrong answer): Classify() pops them.
 * - The previous token comes from the token watcher (clang >= 9, sees macro-expanded tokens) or, before clang 9, from
 *   Parser::getEndOfPreviousToken() re-lexed from the source (a token from a macro expansion maps to the macro name).
 * - Loop body in braces: inject if(__builtin_annotation(0, "pipeline;II=N")) {}
 *   Unbraced loop body (for(...)/while(...)/do just before the pragma): inject the same tokens followed by else, so
 *   that the next statement becomes the else branch and the loop body is still that statement (without the else the
 *   if would become the body and push the statement out of the loop). The else branch is part of the injection so
 *   that a user else after the loop keeps binding to the user's if, and an if (not a switch) keeps break inside the
 *   statement bound to the loop. The else cannot be injected in a braced body: a declaration or a '}' may follow.
 * - Inside a function, any other position (if/else/switch body, braced or not, plain { } block, statement expression)
 *   is an error reported here, as Vitis HLS accepts the pragma only directly in a loop body or in a function body.
 * - Function scope (and class or file scope) goes through the generic attribute parsing to operator(), i.e. function
 *   pipelining, which rejects a pragma that is not at function scope (e.g. a lambda, or a loop of a member function
 *   defined in its class, whose tokens are read at class scope).
 */
class PipelineHLSPragmaHandler : public HLSPragmaAnalyzer, public HLSPragmaParser
{
   enum class PragmaPosition
   {
      UnbracedLoopBody,
      LoopBody,
      Function,
      /// inside a function, but neither directly in a loop body nor at function scope
      Invalid
   };

   static constexpr const char* PositionError =
       "#pragma HLS pipeline must be at function scope or directly inside a loop body";

   CompilerInstance& _CI;
   const int _parseAction;
#if PANDA_LLVM_CLANG_MAJOR >= 9
   /// last token handed to the parser, set by the token watcher
   Token _prevTok;
#endif
   /// location of the 'else' injected by the last unbraced-body pragma: a second pragma right after it is on the same
   /// unbraced body
   SourceLocation _injectedElseLoc;

   bool isFunctionScope(const FunctionDecl* FD, const clang::SourceLocation& pragmaLoc) const
   {
      for(const auto& stmt : FD->getBody()->children())
      {
         const auto endLoc =
#if PANDA_LLVM_CLANG_MAJOR >= 7
             stmt->getEndLoc();
#else
             stmt->getLocEnd();
#endif
         if(pragmaLoc < endLoc)
         {
            return pragmaLoc <
#if PANDA_LLVM_CLANG_MAJOR >= 7
                   stmt->getBeginLoc();
#else
                   stmt->getLocStart();
#endif
         }
      }
      return true;
   }

   /// Kind of the token the parser is consuming while the pragma is read (the token just before the pragma)
   tok::TokenKind PrevTokenKind(Preprocessor& PP, bool& isInjectedElse) const
   {
#if PANDA_LLVM_CLANG_MAJOR >= 9
      isInjectedElse =
          _injectedElseLoc.isValid() && _prevTok.is(tok::kw_else) && _prevTok.getLocation() == _injectedElseLoc;
      return _prevTok.getKind();
#else
      isInjectedElse = false;
      // The parser registers itself as the preprocessor's code completion handler; getEndOfPreviousToken() is public
      auto P = static_cast<Parser*>(PP.getCodeCompletionHandler());
      if(!P)
      {
         return tok::unknown;
      }
      const auto End = P->getEndOfPreviousToken();
      if(End.isInvalid())
      {
         return tok::unknown;
      }
      auto& SM = PP.getSourceManager();
      const auto Begin = Lexer::GetBeginningOfToken(End.getLocWithOffset(-1), SM, PP.getLangOpts());
      if(_injectedElseLoc.isValid() && Begin == _injectedElseLoc)
      {
         isInjectedElse = true;
         return tok::kw_else;
      }
      Token T;
      if(Lexer::getRawToken(Begin, T, SM, PP.getLangOpts()))
      {
         return tok::unknown;
      }
      if(T.is(tok::raw_identifier))
      {
         return T.getRawIdentifier() == "do"   ? tok::kw_do :
                T.getRawIdentifier() == "else" ? tok::kw_else :
                                                 tok::identifier;
      }
      return T.getKind();
#endif
   }

   /// A block or a function body: where the scopes of a finished statement end
   static bool IsBlockScope(const Scope* S)
   {
#if PANDA_LLVM_CLANG_MAJOR >= 6
      return S->getFlags() & (Scope::CompoundStmtScope | Scope::FnScope);
#else
      // No CompoundStmtScope before clang 6: a block is a scope without statement flags. The scope of an unbraced C99
      // loop body has the same flags, so a pragma right after an unbraced loop body is taken as inside the loop.
      return (S->getFlags() & Scope::FnScope) ||
             !(S->getFlags() & (Scope::ControlScope | Scope::BreakScope | Scope::ContinueScope | Scope::SwitchScope));
#endif
   }

   PragmaPosition Classify(Preprocessor& PP) const
   {
      if(!_CI.hasSema() || !_CI.getSema().getCurScope())
      {
         return PragmaPosition::Function;
      }
      bool isInjectedElse;
      const auto prev = PrevTokenKind(PP, isInjectedElse);
      const Scope* S = _CI.getSema().getCurScope();
      const bool inFunction = S->getFnParent() != nullptr;
      // 'do': the do scope is pushed after this token, so the token itself tells the position
      if(prev == tok::kw_do || isInjectedElse)
      {
         return PragmaPosition::UnbracedLoopBody;
      }
      if(prev == tok::r_paren && inFunction)
      {
         // ')' of for(...)/while(...): the current scope is the loop scope itself, no block has been opened.
         // Any other ')' just before a pragma closes an if(...)/switch(...) header (in C89 if has no scope of its own)
         return (S->getFlags() & Scope::ContinueScope) ? PragmaPosition::UnbracedLoopBody : PragmaPosition::Invalid;
      }
      // A user 'else': the body of an else branch (C99/C++ also leave the if scope current, handled below)
      if(prev == tok::kw_else && inFunction)
      {
         return PragmaPosition::Invalid;
      }
      // The parser pops a scope only after reading the token that follows the construct, and here that token is the
      // pragma. So when the token before the pragma ends a construct, the scopes of that construct are still on the
      // stack and must be skipped:
      // - '}': the block it closes is still current, e.g. the body of
      //      for(...) { ... }
      //      #pragma HLS pipeline      <- function scope, not the loop
      //   and so are the statements that end with that block (the for scope above, an if around it, ...).
      // - ';': the statements that end with it are still current, e.g. the scopes of an unbraced loop body:
      //      for(...)
      //         acc += x;
      //      #pragma HLS pipeline      <- function scope, not the loop
      //   Inside a braced block a ';' changes nothing: the current scope already is the block.
      if(prev == tok::r_brace)
      {
         S = S->getParent();
      }
      if(prev == tok::r_brace || prev == tok::semi)
      {
         while(S && !IsBlockScope(S))
         {
            S = S->getParent();
         }
      }
      if(!S || !(S->getFnParent()))
      {
         // Class or file scope: generic path, operator() decides
         return PragmaPosition::Function;
      }
      if(!IsBlockScope(S))
      {
         // Unbraced body of an if/else/switch (the scope of the statement, not of a block)
         return PragmaPosition::Invalid;
      }
      if(S->getFlags() & Scope::FnScope)
      {
         // Function body (a lambda body too: operator() rejects it)
         return PragmaPosition::Function;
      }
      // A braced loop body is a block whose parent is the loop scope (the C99 inner body scope is pushed only for an
      // unbraced body). Any other block (if/else/switch body, plain { }, statement expression) is not a valid position,
      // as in Vitis HLS, which ignores the pragma there with a warning.
      return S->getParent() && (S->getParent()->getFlags() & Scope::ContinueScope) ? PragmaPosition::LoopBody :
                                                                                       PragmaPosition::Invalid;
   }

   void InjectLoopAnnotation(Preprocessor& PP, const Token& PragmaTok, PragmaPosition pos, const std::string& Annot)
   {
      llvm::SmallVector<Token, 16> Toks;
      const auto loc = PragmaTok.getLocation();
      auto Ident = [&](llvm::StringRef Name) {
         Token T;
         T.startToken();
         IdentifierInfo* IInfo = PP.getIdentifierInfo(Name);
         T.setIdentifierInfo(IInfo);
         T.setKind(IInfo->getTokenID());
         T.setLocation(loc);
         Toks.push_back(T);
      };
      auto Punct = [&](tok::TokenKind K) {
         Token T;
         T.startToken();
         T.setKind(K);
         T.setLocation(loc);
         Toks.push_back(T);
      };
      auto Literal = [&](tok::TokenKind K, llvm::StringRef Text) {
         Token T;
         T.startToken();
         T.setKind(K);
         PP.CreateString(Text, T);
         T.setLocation(loc);
         Toks.push_back(T);
      };
      // if(__builtin_annotation(0, "pipeline;II=N")) {} [else]
      // {} and not ;: without an else, an empty ; body on the pragma line triggers -Wempty-body
      Ident("if");
      Punct(tok::l_paren);
      Ident("__builtin_annotation");
      Punct(tok::l_paren);
      Literal(tok::numeric_constant, "0");
      Punct(tok::comma);
      Literal(tok::string_literal, "\"" + Annot + "\"");
      Punct(tok::r_paren);
      Punct(tok::r_paren);
      Punct(tok::l_brace);
      Punct(tok::r_brace);
      if(pos == PragmaPosition::UnbracedLoopBody)
      {
         Ident("else");
         _injectedElseLoc = loc;
      }

      auto Buffer = make_unique<Token[]>(Toks.size());
      std::copy(Toks.begin(), Toks.end(), Buffer.get());
      PP.EnterTokenStream(std::move(Buffer), Toks.size(),
                          /*DisableMacroExpansion=*/true
#if PANDA_LLVM_CLANG_MAJOR >= 9
                          ,
                          /*IsReinject=*/false
#endif
      );
   }

 public:
   PipelineHLSPragmaHandler(CompilerInstance& CI, PrintingPolicy& pp, int ParseAction,
                            std::map<std::string, func_attr_t>& func_attributes)
       : HLSPragmaAnalyzer(CI.getASTContext(), pp, func_attributes),
         HLSPragmaParser(),
         _CI(CI),
         _parseAction(ParseAction)
   {
#if PANDA_LLVM_CLANG_MAJOR >= 9
      _prevTok.startToken();
#endif
   }
   ~PipelineHLSPragmaHandler() = default;

#if PANDA_LLVM_CLANG_MAJOR >= 9
   /// Called by the token watcher for every token handed to the parser
   void TokenSeen(const Token& T)
   {
      _prevTok = T;
   }
#endif

   bool HandlePragma(Preprocessor& PP,
#if PANDA_LLVM_CLANG_MAJOR >= 9
                     PragmaIntroducer
#else
                     PragmaIntroducerKind
#endif
                         Introducer,
                     Token& PragmaTok, Token& PipelineTok) override
   {
      // Classify before lexing anything else: the position is the one of the token just before the pragma
      const auto pos = Classify(PP);
      if(pos == PragmaPosition::Function)
      {
         return false;
      }

      // On an early return the preprocessor discards the rest of the pragma line
      if(pos == PragmaPosition::Invalid)
      {
         ReportError(PragmaTok.getLocation(), PositionError);
         return true;
      }

      // Bare pragma, or exactly one II = N. The whole line must be read before injecting tokens.
      Token Tok;
      const auto LexIs = [&](tok::TokenKind K) {
         PP.Lex(Tok);
         return Tok.is(K);
      };
      std::string Annot = "pipeline";
      if(!LexIs(tok::eod))
      {
         const bool isII = iequals(PP.getSpelling(Tok), "II") && LexIs(tok::equal) && LexIs(tok::numeric_constant);
         if(isII)
         {
            // numeric_constant also covers 2.5, 0x2, 2u: only a decimal integer is accepted (0 = bare pragma)
            unsigned II;
            if(llvm::StringRef(PP.getSpelling(Tok)).getAsInteger(10, II))
            {
               ReportError(Tok.getLocation(), "Loop pipelining initiation interval must be a decimal integer");
               return true;
            }
            Annot += ";II=" + std::to_string(II);
         }
         if(!isII || !LexIs(tok::eod))
         {
            ReportError(Tok.getLocation(), "Unexpected token");
            return true;
         }
      }

      if(_parseAction & ParseAction_Optimize)
      {
         InjectLoopAnnotation(PP, PragmaTok, pos, Annot);
      }
      return true;
   }

   void operator()(FunctionDecl* FD, const pragma_line_t& p) override
   {
      if(!(_parseAction & ParseAction_Analyze))
      {
         return;
      }
      if(!isFunctionScope(FD, p.pragmaLoc))
      {
         // Also reached by a loop inside a member function defined in its class: its tokens are read at class scope
         ReportError(p.pragmaLoc, PositionError);
         return;
      }
      auto& func_attr = GetFuncAttr(FD).attrs;
      for(const auto& attr : p.attrs)
      {
         if(iequals(attr.first.id, "style"))
         {
            if(!(iequals(attr.second, "stp") || iequals(attr.second, "flp") || iequals(attr.second, "frp")))
            {
               ReportError(attr.first.loc, "Not supported function pipelining style");
            }
         }
         else if(iequals(attr.first.id, "II"))
         {
            // Not std::stoi: it throws (and aborts clang) on II=abc or on an out-of-range value
            unsigned II;
            if(llvm::StringRef(attr.second).getAsInteger(10, II) || II == 0)
            {
               ReportError(attr.first.loc, "Pipelining initiation interval must be a positive integer value");
            }
         }
         else if(iequals(attr.first.id, "off"))
         {
            if(attr.second.size())
            {
               ReportError(attr.first.loc, "Unexpected argument value");
            }
            func_attr[key_loc_t("pipeline_style", attr.first.loc)] = "off";
            continue;
         }
         else
         {
            ReportError(attr.first.loc, "Unexpected attribute");
            continue;
         }
         auto it_new = func_attr.emplace(key_loc_t("pipeline_" + to_lower(attr.first.id), attr.first.loc), attr.second);
         if(!it_new.second)
         {
            ReportDuplicate(attr.first.loc, it_new.first->first.loc,
                            "Duplicate definition of attribute '" + attr.first.id + "'");
         }
      }
      func_attr.emplace(key_loc_t("pipeline_ii", p.loc), "1");
      func_attr.emplace(key_loc_t("pipeline_style", p.loc), "frp");
   }

   static const char* PragmaKeyword;
};
const char* PipelineHLSPragmaHandler::PragmaKeyword = "pipeline";

class InlineHLSPragmaHandler : public HLSPragmaAnalyzer, public HLSPragmaParser
{
 public:
   InlineHLSPragmaHandler(ASTContext& ctx, PrintingPolicy& pp, std::map<std::string, func_attr_t>& func_attributes)
       : HLSPragmaAnalyzer(ctx, pp, func_attributes), HLSPragmaParser()
   {
   }
   ~InlineHLSPragmaHandler() = default;

   void operator()(FunctionDecl* FD, const pragma_line_t& p) override
   {
      if(p.attrs.size() > 1)
      {
         ReportError(p.loc, "Unexpected attributes");
         return;
      }
      else if(p.attrs.size() == 1)
      {
         const auto& attr = *p.attrs.begin();
         if(iequals(attr.first.id, "recursive"))
         {
#if PANDA_LLVM_CLANG_MAJOR >= 10
            FD->addAttr(AlwaysInlineAttr::CreateImplicit(FD->getASTContext()));
#else
            FD->addAttr(
                AlwaysInlineAttr::CreateImplicit(FD->getASTContext(), AlwaysInlineAttr::Spelling::Keyword_forceinline));
#endif
            FD->dropAttr<NoInlineAttr>();
         }
         else if(iequals(attr.first.id, "off"))
         {
            FD->addAttr(NoInlineAttr::CreateImplicit(FD->getASTContext()));
            FD->dropAttr<AlwaysInlineAttr>();
         }
         else
         {
            ReportError(attr.first.loc, "Unknown inline mode");
            return;
         }
         if(!FD->isDependentContext())
         {
            GetFuncAttr(FD).attrs.emplace(key_loc_t("inline", attr.first.loc), to_lower(attr.first.id));
         }
      }
      else
      {
#if PANDA_LLVM_CLANG_MAJOR >= 10
         FD->addAttr(AlwaysInlineAttr::CreateImplicit(FD->getASTContext()));
#else
         FD->addAttr(
             AlwaysInlineAttr::CreateImplicit(FD->getASTContext(), AlwaysInlineAttr::Spelling::Keyword_forceinline));
#endif
         if(!FD->isDependentContext())
         {
            GetFuncAttr(FD).attrs.emplace(key_loc_t("inline", p.loc), "self");
         }
      }
   }

   bool allowDependentFunctionDecl() const override
   {
      return true;
   }

   void finalize(FunctionDecl* FD) override
   {
      std::string inline_attr;
      if(FD->hasAttr<NoInlineAttr>())
      {
         inline_attr = "off";
      }
      else if(FD->hasAttr<AlwaysInlineAttr>())
      {
         inline_attr = "self";
      }
      if(inline_attr.size())
      {
         GetFuncAttr(FD).attrs.emplace(key_loc_t("inline", FD->getLocation()), inline_attr);
      }
   }

   static const char* PragmaKeyword;
};
const char* InlineHLSPragmaHandler::PragmaKeyword = "inline";

#if PANDA_LLVM_CLANG_MAJOR < 16
namespace
{
   struct PragmaLoopHintInfo
   {
      Token PragmaName;
      Token Option;
      ArrayRef<Token> Toks;
   };
} // end anonymous namespace
#endif

class UnrollHLSPragmaHandler : public HLSPragmaAnalyzer, public HLSPragmaParser
{
   bool HandlePragma(Preprocessor& PP,
#if PANDA_LLVM_CLANG_MAJOR >= 9
                     PragmaIntroducer
#else
                     PragmaIntroducerKind
#endif
                         Introducer,
                     Token& PragmaTok, Token& UnrollTok0) override
   {
      Token Tok;
      bool disable_unroll = false;
      Token UnrollFactor;
      UnrollFactor.startToken();

      for(PP.Lex(Tok); Tok.isNot(tok::eod);)
      {
         const auto id = PP.getSpelling(Tok);
         if(iequals(id, "factor"))
         {
            PP.Lex(Tok);
            if(Tok.is(tok::equal))
            {
               PP.Lex(Tok);
               if(Tok.is(tok::numeric_constant))
               {
                  UnrollFactor = Tok;
                  PP.Lex(Tok);
                  continue;
               }
            }
         }
         else if(iequals(id, "off"))
         {
            PP.Lex(Tok);
            if(Tok.is(tok::equal))
            {
               PP.Lex(Tok);

               if(Tok.is(tok::kw_true))
               {
                  disable_unroll = true;
               }
               else
               {
                  const auto idTrue = PP.getSpelling(Tok);
                  if(iequals(idTrue, "true"))
                  {
                     disable_unroll = true;
                  }
               }
               if(disable_unroll)
               {
                  PP.Lex(Tok);
                  continue;
               }
            }
         }
         ReportError(Tok.getLocation(), "Unexpected token");
         return true;
      }

      auto* Info = new(PP.getPreprocessorAllocator()) PragmaLoopHintInfo;
      Token UnrollTok = UnrollTok0;
      if(disable_unroll)
      {
         UnrollTok.setIdentifierInfo(PP.getIdentifierInfo("nounroll"));
      }
      else
      {
         UnrollTok.setIdentifierInfo(PP.getIdentifierInfo("unroll"));
      }
      Info->PragmaName = UnrollTok;
      Info->Option.startToken();
      if(UnrollFactor.isNot(tok::unknown))
      {
         SmallVector<Token, 2> ValueList;

         Token EOFTok;
         EOFTok.startToken();
         EOFTok.setKind(tok::eof);
         EOFTok.setLocation(Tok.getLocation());

         ValueList.push_back(UnrollFactor);
         ValueList.push_back(EOFTok);
#if PANDA_LLVM_CLANG_MAJOR >= 9
         for(auto& T : ValueList)
         {
            T.setFlag(Token::IsReinjected);
         }
#endif
         Info->Toks =
#if PANDA_LLVM_CLANG_MAJOR > 13
             ArrayRef(ValueList).copy(PP.getPreprocessorAllocator());
#else
             makeArrayRef(ValueList).copy(PP.getPreprocessorAllocator());
#endif
      }
      auto TokenArray = make_unique<Token[]>(1);
      TokenArray[0].startToken();
      TokenArray[0].setKind(tok::annot_pragma_loop_hint);
      TokenArray[0].setLocation(Info->PragmaName.getLocation());
      TokenArray[0].setAnnotationEndLoc(Info->PragmaName.getLocation());
      TokenArray[0].setAnnotationValue(static_cast<void*>(Info));
      PP.EnterTokenStream(std::move(TokenArray), 1,
                          /*DisableMacroExpansion=*/false
#if PANDA_LLVM_CLANG_MAJOR >= 9
                          ,
                          /*IsReinject=*/false
#endif
      );

      return true;
   }

 public:
   UnrollHLSPragmaHandler(ASTContext& ctx, PrintingPolicy& pp, std::map<std::string, func_attr_t>& func_attributes)
       : HLSPragmaAnalyzer(ctx, pp, func_attributes), HLSPragmaParser()
   {
   }

   ~UnrollHLSPragmaHandler() = default;

   static const char* PragmaKeyword;
};
const char* UnrollHLSPragmaHandler::PragmaKeyword = "unroll";

class DataflowHLSPragmaHandler : public HLSPragmaAnalyzer, public HLSPragmaParser
{
   int _parseAction;

   void forceNoInline(FunctionDecl* FD) const
   {
      if(_parseAction & ParseAction_Optimize)
      {
         if(!FD->hasAttr<NoInlineAttr>())
         {
            FD->addAttr(NoInlineAttr::CreateImplicit(FD->getASTContext()));
            FD->dropAttr<AlwaysInlineAttr>();
         }
         FD->dropAttr<InternalLinkageAttr>();
      }
   }

 public:
   DataflowHLSPragmaHandler(ASTContext& ctx, PrintingPolicy& pp, int ParseAction,
                            std::map<std::string, func_attr_t>& func_attributes)
       : HLSPragmaAnalyzer(ctx, pp, func_attributes), HLSPragmaParser(), _parseAction(ParseAction)
   {
   }
   ~DataflowHLSPragmaHandler() = default;

   void operator()(FunctionDecl* FD, const pragma_line_t& p) override
   {
      for(auto& attr : p.attrs)
      {
         ReportError(attr.first.loc, "Unexpected attribute");
      }
      GetFuncAttr(FD).attrs.emplace(key_loc_t("dataflow_top", p.loc), "1");
   }

   void finalize(FunctionDecl* FD) override
   {
      if(FD->isDependentContext())
      {
         return;
      }
      const auto functionSym = MangledName(FD);
      if(_func_attributes.find(functionSym) != _func_attributes.end())
      {
         auto& attrs = _func_attributes.find(functionSym)->second.attrs;
         if(attrs.find(key_loc_t("dataflow_top", SourceLocation())) != attrs.end() &&
            attrs.find(key_loc_t("dataflow_top", SourceLocation()))->second == "1")
         {
            bool hasModule = false;
            LLVM_DEBUG(dbgs() << "DATAFLOW: " << functionSym << "\n");
            forceNoInline(FD);

#if PANDA_LLVM_CLANG_MAJOR < 11
            for(auto* stmt : FD->getBody()->children())
            {
               if(auto callExpr = dyn_cast<CallExpr>(stmt))
               {
                  const auto calleeDecl = callExpr->getDirectCallee();
                  if(calleeDecl && !calleeDecl->isConstexpr())
                  {
                     LLVM_DEBUG(dbgs() << " -> " << MangledName(calleeDecl) << "\n");
                     GetFuncAttr(calleeDecl).attrs[key_loc_t("dataflow_module", SourceLocation())] = "1";
                     GetFuncAttr(calleeDecl).attrs[key_loc_t("inline", SourceLocation())] = "off";
                     forceNoInline(calleeDecl);

                     hasModule = true;
                  }
                  else if(callExpr->isTypeDependent())
                  {
                     return;
                  }
               }
            }
#else
            CallGraph CG;
            CG.addToCallGraph(FD);
            for(auto callee : *CG.getOrInsertNode(FD))
            {
               auto calleeDecl = (*callee).getDecl()->getAsFunction();
               if(calleeDecl && !calleeDecl->isConstexpr())
               {
                  LLVM_DEBUG(dbgs() << " -> " << MangledName(calleeDecl) << "\n");
                  GetFuncAttr(calleeDecl).attrs[key_loc_t("dataflow_module", SourceLocation())] = "1";
                  GetFuncAttr(calleeDecl).attrs[key_loc_t("inline", SourceLocation())] = "off";
                  forceNoInline(calleeDecl);
                  hasModule = true;
               }
            }
            if(!hasModule)
            {
               ReportError(FD->getLocation(), "Dataflow function has no valid submodule");
               return;
            }
#endif
         }
      }
   }

   static const char* PragmaKeyword;
};
const char* DataflowHLSPragmaHandler::PragmaKeyword = "dataflow";

class CacheHLSPragmaHandler : public HLSPragmaAnalyzer, public HLSPragmaParser
{
 public:
   CacheHLSPragmaHandler(ASTContext& ctx, PrintingPolicy& pp, std::map<std::string, func_attr_t>& func_attributes)
       : HLSPragmaAnalyzer(ctx, pp, func_attributes), HLSPragmaParser()
   {
   }
   ~CacheHLSPragmaHandler() = default;

   void operator()(FunctionDecl* FD, const pragma_line_t& p) override
   {
      auto bundleName = p.attrs.find(key_loc_t("bundle", SourceLocation()));
      if(bundleName == p.attrs.end())
      {
         ReportError(p.loc, "Missing bundle name");
         return;
      }
      auto& iface = GetFuncAttr(FD).ifaces.bundles[bundleName->second];
      for(const auto& attr : p.attrs)
      {
         if(iequals(attr.first.id, "bundle"))
         {
            iface.emplace(key_loc_t("global", attr.first.loc), "1");
            iface.emplace(key_loc_t("name", attr.first.loc), attr.second);
            continue;
         }
         else if(iequals(attr.first.id, "bus_size"))
         {
            auto bus_size = std::stoi(attr.second);
            if(bus_size < 32 || bus_size > 1024 || (bus_size & (bus_size - 1)) != 0)
            {
               ReportError(attr.first.loc, "Invalid cache bus size");
               continue;
            }
         }
         else if(iequals(attr.first.id, "ways"))
         {
            if(std::stoi(attr.second) <= 0)
            {
               ReportError(attr.first.loc, "Invalid cache way count");
               continue;
            }
         }
         else if(iequals(attr.first.id, "line_count"))
         {
            if(std::stoi(attr.second) <= 0)
            {
               ReportError(attr.first.loc, "Invalid cache line count");
               continue;
            }
         }
         else if(iequals(attr.first.id, "line_size"))
         {
            if(std::stoi(attr.second) <= 0)
            {
               ReportError(attr.first.loc, "Invalid cache line size");
               continue;
            }
         }
         else if(iequals(attr.first.id, "num_write_outstanding"))
         {
            if(std::stoi(attr.second) <= 0)
            {
               ReportError(attr.first.loc, "Invalid number of outstanding write operations");
               continue;
            }
         }
         else if(iequals(attr.first.id, "rep_policy"))
         {
            if(attr.second != "lru" && attr.second != "tree")
            {
               ReportError(attr.first.loc, "Invalid cache replacement policy");
               continue;
            }
         }
         else if(iequals(attr.first.id, "write_policy"))
         {
            if(attr.second != "wb" && attr.second != "wt")
            {
               ReportError(attr.first.loc, "Invalid cache write policy");
               continue;
            }
         }
         else
         {
            ReportError(attr.first.loc, "Unexpected attribute");
            continue;
         }
         iface.emplace(key_loc_t("global", attr.first.loc), "1");
         auto it_new = iface.emplace(key_loc_t("cache_" + attr.first.id, attr.first.loc), attr.second);
         if(!it_new.second)
         {
            ReportDuplicate(attr.first.loc, it_new.first->first.loc,
                            "Duplicate definition of attribute '" + attr.first.id + "'");
         }
      }
      if(iface.find(key_loc_t("cache_line_count", SourceLocation())) == iface.end())
      {
         ReportError(p.loc, "Missing cache line count attribute");
         return;
      }
      if(iface.find(key_loc_t("cache_line_size", SourceLocation())) == iface.end())
      {
         ReportError(p.loc, "Missing cache line size attribute");
         return;
      }
   }

   void finalize(FunctionDecl* FD) override
   {
      const auto functionSym = MangledName(FD);
      const auto funcIt = _func_attributes.find(functionSym);
      if(funcIt == _func_attributes.end())
      {
         return;
      }
      auto& func_ifaces = funcIt->second.ifaces;
      for(const auto& bundle : func_ifaces.bundles)
      {
         const auto& iface = bundle.second;
         if(iface.find(key_loc_t("cache_line_count", SourceLocation())) != iface.end() &&
            iface.find(key_loc_t("mode", SourceLocation())) == iface.end())
         {
            auto nameAttr = iface.find(key_loc_t("name", SourceLocation()));
            const auto loc = nameAttr != iface.end() ? nameAttr->first.loc : FD->getLocation();
            ReportError(loc, "Cache pragma references unknown interface bundle '" + bundle.first + "'");
         }
      }
   }

   static const char* PragmaKeyword;
};
const char* CacheHLSPragmaHandler::PragmaKeyword = "cache";

class BusHLSPragmaHandler : public HLSPragmaAnalyzer, public HLSPragmaParser
{
 public:
   BusHLSPragmaHandler(ASTContext& ctx, PrintingPolicy& pp, std::map<std::string, func_attr_t>& func_attributes)
       : HLSPragmaAnalyzer(ctx, pp, func_attributes), HLSPragmaParser()
   {
   }
   ~BusHLSPragmaHandler() = default;

   void operator()(FunctionDecl* FD, const pragma_line_t& p) override
   {
      auto& iface = GetFuncAttr(FD).ifaces.bundles["bus"];
      iface.emplace(key_loc_t("name", SourceLocation()), "bus");
      iface.emplace(key_loc_t("global", SourceLocation()), "1");
      for(const auto& attr : p.attrs)
      {
         if(iequals(attr.first.id, "bank_number"))
         {
            auto bank_number = std::stoi(attr.second);
            if((bank_number & (bank_number - 1)) != 0 || bank_number <= 0)
            {
               ReportError(attr.first.loc, "Invalid bank number");
               continue;
            }
         }
         else if(iequals(attr.first.id, "chunk_size"))
         {
            auto bank_chunk = std::stoi(attr.second);
            if((bank_chunk & (bank_chunk - 1)) != 0 || bank_chunk <= 0)
            {
               ReportError(attr.first.loc, "Invalid bank chunk");
               continue;
            }
         }
         else if(iequals(attr.first.id, "mode"))
         {
            if(attr.second != "m_axi" && attr.second != "minimal")
            {
               ReportError(attr.first.loc, "Invalid bus mode");
               continue;
            }
         }
         else
         {
            ReportError(attr.first.loc, "Unexpected attribute");
            continue;
         }
         iface.emplace(key_loc_t("global", attr.first.loc), "1");
         auto it_new = iface.emplace(key_loc_t(attr.first.id, attr.first.loc), attr.second);
         if(!it_new.second)
         {
            ReportDuplicate(attr.first.loc, it_new.first->first.loc,
                            "Duplicate definition of attribute '" + attr.first.id + "'");
         }
      }
      iface.emplace(key_loc_t("alignment", SourceLocation()), "1");
      iface.emplace(key_loc_t("bank_number", SourceLocation()), "0");
      iface.emplace(key_loc_t("mode", SourceLocation()), "minimal");
   }

   static const char* PragmaKeyword;
};
const char* BusHLSPragmaHandler::PragmaKeyword = "bus";

class InterfaceHLSPragmaHandler : public HLSPragmaAnalyzer, public HLSPragmaParser
{
   CompilerInstance& _CI;
   SourceManager& _SM;
   int _parseAction;

   static const std::map<std::string, std::string> _ifMapper;

   const NamedDecl* getBaseTypeDecl(const QualType& qt) const
   {
      const clang::Type* ty = qt.getTypePtr();
      NamedDecl* ND = nullptr;

      if(ty->isPointerType() || ty->isReferenceType())
      {
         return getBaseTypeDecl(ty->getPointeeType());
      }
      if(isa<ElaboratedType>(ty))
      {
         return getBaseTypeDecl(ty->getAs<ElaboratedType>()->getNamedType());
      }
      if(isa<TypedefType>(ty) || ty->getTypeClass() == clang::Type::Typedef)
      {
         return getBaseTypeDecl(ty->getAs<TypedefType>()->getDecl()->getUnderlyingType());
      }
      if(ty->isRecordType())
      {
         ND = ty->getAs<RecordType>()->getDecl();
      }
      else if(ty->isEnumeralType())
      {
         ND = ty->getAs<EnumType>()->getDecl();
      }
      else if(ty->isArrayType())
      {
         return getBaseTypeDecl(ty->castAsArrayTypeUnsafe()->getElementType());
      }
      return ND;
   }

   QualType RemoveTypedef(QualType t) const
   {
      if(t->getTypeClass() == clang::Type::Typedef)
      {
         return RemoveTypedef(t->getAs<TypedefType>()->getDecl()->getUnderlyingType());
      }
      else if(t->getTypeClass() == clang::Type::Elaborated && !t->isClassType())
      {
         return RemoveTypedef(t->getAs<ElaboratedType>()->getNamedType());
      }
      return t;
   }

   std::string GetTypeNameCanonical(const QualType& t, const PrintingPolicy& pp) const
   {
      auto typeName = t->getCanonicalTypeInternal().getAsString(pp);
      const auto key = std::string("class ");
      const auto constkey = std::string("const class ");
      if(typeName.find(key) == 0)
      {
         typeName = typeName.substr(key.size());
      }
      else if(typeName.find(constkey) == 0)
      {
         typeName = typeName.substr(constkey.size());
      }
      return typeName;
   }

   std::string getIncludePaths(const QualType& type)
   {
      std::string includes;
      if(const auto BTD = getBaseTypeDecl(type))
      {
         const auto include_file = _SM.getPresumedLoc(BTD->getSourceRange().getBegin(), false).getFilename();
         includes = include_file;
      }
      const auto tmpl_decl = dyn_cast_or_null<ClassTemplateSpecializationDecl>(type->getAsTagDecl());
      if(tmpl_decl)
      {
         const auto& args = tmpl_decl->getTemplateArgs();
         for(auto i = 0U; i < args.size(); ++i)
         {
            const auto& argT = args[i];
            if(argT.getKind() == TemplateArgument::ArgKind::Type)
            {
               if(const auto BTD = getBaseTypeDecl(argT.getAsType()))
               {
                  const auto include_file = _SM.getPresumedLoc(BTD->getSourceRange().getBegin(), false).getFilename();
                  includes += std::string(";") + include_file;
               }
            }
         }
      }
      return includes;
   }

   void materializeCompleteTypeImpl(const SourceLocation& loc, QualType T, std::set<const clang::Type*>& visited) const
   {
      auto& ASTContext = _CI.getASTContext();
      T = T.IgnoreParens().getLocalUnqualifiedType();
      if(T.isNull() || T->isDependentType() || T->isVoidType() || T->isFunctionType())
      {
         return;
      }

      if(T->isReferenceType())
      {
         return;
      }
      if(T->isPointerType())
      {
         return;
      }
      if(const auto* ET = T->getAs<ElaboratedType>())
      {
         materializeCompleteTypeImpl(loc, ET->getNamedType(), visited);
         return;
      }
      if(const auto* TT = T->getAs<TypedefType>())
      {
         materializeCompleteTypeImpl(loc, TT->getDecl()->getUnderlyingType(), visited);
         return;
      }

      const auto* canonicalType = T.getCanonicalType().getTypePtrOrNull();
      if(!canonicalType || !visited.insert(canonicalType).second)
      {
         return;
      }

      if(const auto* AT = ASTContext.getAsArrayType(T))
      {
         materializeCompleteTypeImpl(loc, AT->getElementType(), visited);
      }

      const auto payloadType = getChannelPayloadType(T);
      if(!payloadType.isNull())
      {
         materializeCompleteTypeImpl(loc, payloadType, visited);
      }

      if(const auto* specializationDecl = dyn_cast_or_null<ClassTemplateSpecializationDecl>(T->getAsTagDecl()))
      {
         const auto& templateArgs = specializationDecl->getTemplateArgs();
         for(unsigned i = 0; i < templateArgs.size(); ++i)
         {
            const auto& arg = templateArgs[i];
            if(arg.getKind() == TemplateArgument::ArgKind::Type)
            {
               materializeCompleteTypeImpl(loc, arg.getAsType(), visited);
            }
         }
      }

      (void)_CI.getSema().RequireCompleteType(loc, T, /*DiagID=*/0);
   }

   void materializeCompleteType(const SourceLocation& loc, QualType T) const
   {
      std::set<const clang::Type*> visited;
      materializeCompleteTypeImpl(loc, T, visited);
   }

   int64_t getSizeInBytes(QualType T) const
   {
      if(T.isNull() || T->isDependentType() || T->isIncompleteType())
      {
         return 0;
      }
      return _CI.getASTContext().getTypeSizeInChars(T).getQuantity();
   }

   int64_t getSizeInBytes(const SourceLocation& loc, QualType T) const
   {
      materializeCompleteType(loc, T);
      return getSizeInBytes(T);
   }

   QualType getChannelPayloadType(QualType T) const
   {
      if(T.isNull())
      {
         return QualType();
      }

      const auto* ty = T.getTypePtrOrNull();
      if(!ty)
      {
         return QualType();
      }

      if(ty->isPointerType() || ty->isReferenceType())
      {
         return getChannelPayloadType(ty->getPointeeType());
      }
      if(isa<ElaboratedType>(ty))
      {
         return getChannelPayloadType(ty->getAs<ElaboratedType>()->getNamedType());
      }
      if(isa<TypedefType>(ty) || ty->getTypeClass() == clang::Type::Typedef)
      {
         return getChannelPayloadType(ty->getAs<TypedefType>()->getDecl()->getUnderlyingType());
      }

      const auto* recordType = ty->getAs<RecordType>();
      if(!recordType)
      {
         return QualType();
      }

      const auto* specializationDecl = dyn_cast<ClassTemplateSpecializationDecl>(recordType->getDecl());
      if(!specializationDecl || !specializationDecl->getSpecializedTemplate())
      {
         return QualType();
      }

      const auto templateName = specializationDecl->getSpecializedTemplate()->getQualifiedNameAsString();
      if(templateName != "ac_channel" && templateName != "stream" && templateName != "hls::stream")
      {
         return QualType();
      }

      const auto& templateArgs = specializationDecl->getTemplateArgs();
      if(templateArgs.size() == 0 || templateArgs[0].getKind() != TemplateArgument::ArgKind::Type)
      {
         return QualType();
      }

      return templateArgs[0].getAsType();
   }

   int64_t getInterfaceTypeSizeInBytes(const SourceLocation& loc, QualType T) const
   {
      const auto payloadType = getChannelPayloadType(T);
      return getSizeInBytes(loc, payloadType.isNull() ? T : payloadType);
   }

   bool hasThisParameter(FunctionDecl* FD)
   {
      return FD->isCXXInstanceMember() && !isa<CXXConstructorDecl>(FD) && !isa<CXXDestructorDecl>(FD);
   }

   bool isUnsupportedInterface(FunctionDecl* FD)
   {
      return FD->isVariadic() ||
             llvm::any_of(FD->parameters(), [](const ParmVarDecl* D) { return D->isParameterPack(); });
   }

   std::string removeSpaces(std::string str)
   {
      // The default CentOS 7 system compiler is gcc 4.8.5, which ships an
      // incomplete version of <regex> in libstdc++. As such, the following
      // line of code will not compile with the system compiler or any other
      // compiler that relies on the default system libstdc++. When using
      // toolchains built with /opt/rh/devtoolset-9/ (gcc 9.3.1) or that can
      // provide their own c++ libs, this is no longer an issue.
#ifndef REWRITE_REGEX
      return std::regex_replace(str, std::regex(" ([<>&*])|([<>&*]) | $|^ "), "$1$2");
#else
      const char anchors[] = "[<>&*]";
      const char remove = ' ';

      size_t num_deleted = 0;
      for(int i = str.size() - 1; i > 0; i--)
      {
         char curr = str[i];
         char prev = str[i - 1];

         char curr_in_anchors = 0;
         char prev_in_anchors = 0;
         for(size_t j = 0; j < sizeof(anchors) - 1; j++)
         {
            curr_in_anchors |= (curr == anchors[j]);
            prev_in_anchors |= (prev == anchors[j]);
         }

         // "delete" the curr/prev char by shifting it to the end
         if(curr == remove && (i == str.size() - 1 || prev_in_anchors))
         {
            for(size_t k = i; k < str.size() - 1; k++)
            {
               str[k] = str[k + 1];
            }
            str[str.size() - 1] = curr;
            num_deleted++;
         }
         else if(prev == remove && (i == 1 || curr_in_anchors))
         {
            for(size_t k = i - 1; k < str.size() - 1; k++)
            {
               str[k] = str[k + 1];
            }
            str[str.size() - 1] = prev;
            num_deleted++;
         }
      }

      str.erase(str.end() - num_deleted, str.end());
      return str;
#endif
   }

   static bool IsScalarPartitionInterfaceMode(const std::string& ifaceMode)
   {
      return ifaceMode == "none" || ifaceMode == "ptrdefault" || ifaceMode == "handshake" || ifaceMode == "valid" ||
             ifaceMode == "ovalid" || ifaceMode == "acknowledge";
   }

   void AnalyzeParameterInterface(FunctionDecl* FD, const pragma_line_t& p)
   {
      if(isUnsupportedInterface(FD))
      {
         ReportError(p.loc, "HLS pragma not supported on variadic function declarations");
         return;
      }
      auto portName = p.attrs.find(key_loc_t("port", SourceLocation()));
      if(portName == p.attrs.end())
      {
         ReportError(p.loc, "Missing interface port attribute");
         return;
      }
      if(portName->second.find(',') != std::string::npos)
      {
         const auto& portList = portName->second;
         size_t start = 0;
         while(start <= portList.size())
         {
            const auto end = portList.find(',', start);
            const auto rawPort = portList.substr(start, end == std::string::npos ? std::string::npos : end - start);
            const auto first = rawPort.find_first_not_of(" \t");
            if(first == std::string::npos)
            {
               ReportError(portName->first.loc, "Invalid interface port list");
               return;
            }
            const auto last = rawPort.find_last_not_of(" \t");
            const auto singlePort = rawPort.substr(first, last - first + 1);
            pragma_line_t singlePragma(p.PP, p.pragmaLoc, p.id, p.loc);
            singlePragma.attrs = p.attrs;
            singlePragma.axi_profile_attrs = p.axi_profile_attrs;
            singlePragma.attrs[key_loc_t("port", portName->first.loc)] = singlePort;
            AnalyzeParameterInterface(FD, singlePragma);
            if(end == std::string::npos)
            {
               break;
            }
            start = end + 1;
         }
         return;
      }
      ParmVarDecl* parmDecl = nullptr;
      size_t parmIndex = hasThisParameter(FD) ? 1 : 0; // Account for parameter this in CXX instance function signature
      for(auto par : FD->parameters())
      {
         if((parmDecl = dyn_cast<ParmVarDecl>(par)))
         {
            const auto parName =
                parmDecl->getNameAsString().empty() ? ("P" + std::to_string(parmIndex)) : parmDecl->getNameAsString();
            if(parName == portName->second)
            {
               break;
            }
         }
         ++parmIndex;
      }
      if(!parmDecl)
      {
         ReportError(portName->first.loc, "Unkown port name");
         return;
      }
      LLVM_DEBUG(dbgs() << "PORT: " << portName->second << "\n");
      const auto ifaceModeReq = p.attrs.find(key_loc_t("mode", SourceLocation()));
      if(ifaceModeReq == p.attrs.end())
      {
         ReportError(p.loc, "Missing interface mode attribute");
         return;
      }
      const auto ifaceBundle = p.attrs.find(key_loc_t("bundle", SourceLocation())) != p.attrs.end() ?
                                   p.attrs.find(key_loc_t("bundle", SourceLocation()))->second :
                                   portName->second;
      auto& func_attrs = GetFuncAttr(FD);

      auto& parm_attrs = func_attrs.ifaces.parameters[portName->second];
      parm_attrs.insert(*portName);
      parm_attrs[key_loc_t("index", SourceLocation())] = std::to_string(parmIndex);
      parm_attrs[key_loc_t("bundle", SourceLocation())] = ifaceBundle;
      parm_attrs[key_loc_t("source_restrict", SourceLocation())] =
          parmDecl->getType().isRestrictQualified() ? "1" : "0";
      parm_attrs[key_loc_t("extent_known", SourceLocation())] = "0";
      auto& bundle_attrs = func_attrs.ifaces.bundles[ifaceBundle];
      bundle_attrs[key_loc_t("name", SourceLocation())] = ifaceBundle;
      const auto burst_mode = p.attrs.find(key_loc_t("mode", SourceLocation()));
      const auto process_latency_attr = [&](const key_loc_t& attr_key, const std::string& attr_value) {
         if(burst_mode == p.attrs.end() || burst_mode->second != "m_axi")
         {
            return;
         }
         std::uint32_t value = 0;
         if(panda::utility::parse_axi_profile_decimal(attr_value, 0U, panda::utility::axi_latency_max, value) !=
            panda::utility::bounded_decimal_result::valid)
         {
            ReportError(attr_key.loc, "latency must be an ASCII decimal integer in [0,4294967295]");
            return;
         }
         const auto normalized = std::to_string(value);
         const auto previous = std::find_if(bundle_attrs.begin(), bundle_attrs.end(), [](const auto& entry) {
            return iequals(entry.first.id, "latency");
         });
         if(previous != bundle_attrs.end())
         {
            if(previous->second != normalized)
            {
               ReportError(attr_key.loc, "Conflicting latency values in interface bundle '" + ifaceBundle + "'");
            }
            return;
         }
         bundle_attrs.emplace(key_loc_t("latency", attr_key.loc), normalized);
      };
      const auto process_profile_attr = [&](const key_loc_t& attr_key, const std::string& attr_value) {
         const auto source_attr = to_lower(attr_key.id);
         const std::string profile_attr =
             source_attr == "num_write_outstanding" ? "write_burst_outstanding" : source_attr;
         const bool write_profile = profile_attr == "write_burst_outstanding" ||
                                     profile_attr == "write_fifo_depth";
         const bool outstanding_attr = profile_attr == "num_read_outstanding" ||
                                       profile_attr == "write_burst_outstanding";
         if(burst_mode == p.attrs.end() || burst_mode->second != "m_axi")
         {
            const auto diagnostic = write_profile ?
                "AXI write profile attributes num_write_outstanding, write_burst_outstanding and write_fifo_depth are only valid for mode=m_axi" :
                "AXI read profile attributes num_read_outstanding and read_fifo_depth are only valid for mode=m_axi";
            ReportError(attr_key.loc, diagnostic);
            return;
         }
         std::uint32_t value = 0;
         const auto limit = outstanding_attr ? panda::utility::axi_outstanding_max :
                                                panda::utility::axi_fifo_depth_max;
         const auto minimum = outstanding_attr ? panda::utility::axi_outstanding_min :
                                                 panda::utility::axi_fifo_depth_min;
         const auto parse_result = panda::utility::parse_axi_profile_decimal(attr_value, minimum, limit, value);
         if(parse_result == panda::utility::bounded_decimal_result::invalid_format)
         {
            ReportError(attr_key.loc, source_attr + " must be a decimal integer in its supported range");
            return;
         }
         const bool valid_value = parse_result == panda::utility::bounded_decimal_result::valid &&
                                  (outstanding_attr || panda::utility::is_axi_fifo_depth_valid(value));
         if(!valid_value)
         {
            ReportError(attr_key.loc, source_attr + (outstanding_attr ?
                           " must be an integer in [1,16]" : " must be a power-of-two integer in [1,4096] beats"));
            return;
         }

         const auto normalized_value = std::to_string(value);
         const auto previous = std::find_if(bundle_attrs.begin(), bundle_attrs.end(), [&](const auto& entry) {
            return iequals(entry.first.id, profile_attr.c_str());
         });
         if(previous != bundle_attrs.end())
         {
            if(previous->second != normalized_value)
            {
               const auto diagnostic_attr = source_attr == "num_write_outstanding" ? source_attr : profile_attr;
               ReportError(attr_key.loc,
                           "Conflicting " + diagnostic_attr + " values in interface bundle '" + ifaceBundle + "'");
            }
            return;
         }
         bundle_attrs.emplace(key_loc_t(profile_attr, attr_key.loc), normalized_value);
      };
      for(auto& attr : p.attrs)
      {
         if(iequals(attr.first.id, "num_read_outstanding") || iequals(attr.first.id, "read_fifo_depth") ||
            iequals(attr.first.id, "num_write_outstanding") ||
            iequals(attr.first.id, "write_burst_outstanding") || iequals(attr.first.id, "write_fifo_depth") ||
            iequals(attr.first.id, "latency"))
         {
            // These attributes are validated below from the occurrence-preserving list.
         }
         else if(iequals(attr.first.id, "register") || iequals(attr.first.id, "register_mode") ||
            iequals(attr.first.id, "depth"))
         {
            auto it_res = bundle_attrs.emplace(key_loc_t(to_lower(attr.first.id), attr.first.loc), attr.second);
            if(!it_res.second && it_res.first->second != attr.second)
            {
               ReportDuplicate(attr.first.loc, it_res.first->first.loc,
                               "Mismatching duplicate interface attribute definition");
            }
         }
         else if(iequals(attr.first.id, "offset") || iequals(attr.first.id, "elem_count") ||
                 iequals(attr.first.id, "bank_allocation"))
         {
            parm_attrs.emplace(key_loc_t(to_lower(attr.first.id), attr.first.loc), attr.second);
         }
         else if(iequals(attr.first.id, "max_read_burst_length") ||
                 iequals(attr.first.id, "max_write_burst_length"))
         {
            const auto burst_attr = to_lower(attr.first.id);
            if(burst_mode == p.attrs.end() || burst_mode->second != "m_axi")
            {
               const auto mode_name = burst_mode == p.attrs.end() ? "<unspecified>" : burst_mode->second;
               Report(attr.first.loc, DiagnosticsEngine::Warning,
                      "Ignoring " + burst_attr + " for non-m_axi interface mode '" + mode_name + "'");
               continue;
            }
            std::uint32_t burst_length = 0;
            if(panda::utility::parse_axi_profile_decimal(attr.second, panda::utility::axi_burst_length_min,
                                                         panda::utility::axi_burst_length_max, burst_length) !=
               panda::utility::bounded_decimal_result::valid)
            {
               ReportError(attr.first.loc, "Maximum AXI burst length must be an integer in [1,256]");
               continue;
            }

            const auto normalized_burst_length = std::to_string(burst_length);
            const auto previous = std::find_if(bundle_attrs.begin(), bundle_attrs.end(), [&](const auto& entry) {
               return iequals(entry.first.id, burst_attr.c_str());
            });
            if(previous != bundle_attrs.end())
            {
               if(previous->second != normalized_burst_length)
               {
                  ReportError(attr.first.loc,
                              "Conflicting maximum AXI burst length values in interface bundle '" + ifaceBundle +
                                  "'");
               }
               continue;
            }
            bundle_attrs.emplace(key_loc_t(burst_attr, attr.first.loc), normalized_burst_length);
         }
      }
      for(const auto& attr : p.axi_profile_attrs)
      {
         if(iequals(attr.first.id, "latency"))
         {
            process_latency_attr(attr.first, attr.second);
         }
         else
         {
            process_profile_attr(attr.first, attr.second);
         }
      }

      const auto argType = parmDecl->getType();
      auto& ifaceMode = bundle_attrs[key_loc_t(to_lower(ifaceModeReq->first.id), ifaceModeReq->first.loc)];
      ifaceMode = ifaceModeReq->second;
      if(_ifMapper.find(ifaceMode) != _ifMapper.end())
      {
         ifaceMode = _ifMapper.at(ifaceMode);
         if(ifaceMode.empty())
         {
            ReportError(ifaceModeReq->first.loc, "Interface mode not supported.");
            return;
         }
      }
      auto& parmTypename = parm_attrs[key_loc_t("typename", SourceLocation())];
      auto& parmSizeInBytes = parm_attrs[key_loc_t("size_in_bytes", SourceLocation())];
      auto& parmOriginalTypename = parm_attrs[key_loc_t("original_typename", SourceLocation())];
      auto& parmIncludePaths = parm_attrs[key_loc_t("includes", SourceLocation())];

      const auto manageArray = [&](const ConstantArrayType* CA, bool setInterfaceType) {
         const auto apIntToString = [](const llvm::APInt& apInt) {
#if PANDA_LLVM_CLANG_MAJOR >= 13
            return toString(apInt, 10, false);
#else
            return apInt.toString(10, false);
#endif
         };

         auto OrigTotArraySize = CA->getSize();
         std::string OrigDimensions = apIntToString(OrigTotArraySize);
         std::string Dimensions;
         if(!setInterfaceType)
         {
            Dimensions = "[" + apIntToString(OrigTotArraySize) + "]";
         }
         while(CA->getElementType()->isConstantArrayType())
         {
            CA = cast<ConstantArrayType>(CA->getElementType());
            const auto n_el = CA->getSize();
            Dimensions += "[" + apIntToString(n_el) + "]";
            OrigDimensions += "," + apIntToString(n_el);
            OrigTotArraySize *= n_el;
         }
         if(setInterfaceType)
         {
            ifaceMode = "array";
            auto& array_size = parm_attrs[key_loc_t("elem_count", SourceLocation())];
            auto& array_dims = parm_attrs[key_loc_t("array_dims", SourceLocation())];
            array_size = apIntToString(OrigTotArraySize);
            array_dims = OrigDimensions;
            assert(array_size != "0");
         }
         const auto paramTypeRemTD = RemoveTypedef(CA->getElementType());
         parmTypename = GetTypeNameCanonical(paramTypeRemTD, _PP) + " *";
         parmOriginalTypename =
             GetTypeNameCanonical(CA->getElementType(), _PP) + (Dimensions == "" ? " *" : " (*)" + Dimensions);
         parmIncludePaths = getIncludePaths(paramTypeRemTD);
      };

      if(isa<DecayedType>(argType))
      {
         const auto DT = cast<DecayedType>(argType)->getOriginalType().IgnoreParens();
         if(isa<ConstantArrayType>(DT))
         {
            parm_attrs[key_loc_t("extent_known", SourceLocation())] = "1";
            parmSizeInBytes = std::to_string(getInterfaceTypeSizeInBytes(parmDecl->getLocation(), DT));
            const auto requestedIfaceMode = ifaceMode;
            const auto partitionedScalarIface = IsScalarPartitionInterfaceMode(requestedIfaceMode);
            manageArray(cast<ConstantArrayType>(DT), ifaceMode == "default" || partitionedScalarIface);
            if(partitionedScalarIface)
            {
               ifaceMode = requestedIfaceMode;
            }
         }
         else
         {
            const auto paramTypeRemTD = RemoveTypedef(argType);
            parmSizeInBytes = std::to_string(getInterfaceTypeSizeInBytes(parmDecl->getLocation(), paramTypeRemTD));
            parmTypename = GetTypeNameCanonical(paramTypeRemTD, _PP);
            parmOriginalTypename = GetTypeNameCanonical(argType, _PP);
            parmIncludePaths = getIncludePaths(argType);
         }
         if(ifaceMode != "default")
         {
            const auto partitionedScalarIface = IsScalarPartitionInterfaceMode(ifaceMode);
            if(ifaceMode != "handshake" && ifaceMode != "fifo" && ifaceMode != "array" && ifaceMode != "bus" &&
               ifaceMode != "m_axi" && ifaceMode != "axis" && !partitionedScalarIface)
            {
               ReportError(ifaceModeReq->first.loc, "Invalid HLS interface mode");
               return;
            }
         }
      }
      else if(argType->isPointerType() || argType->isReferenceType())
      {
         const auto ptdType = argType->getPointeeType().IgnoreParens();
         parmSizeInBytes = std::to_string(getInterfaceTypeSizeInBytes(parmDecl->getLocation(), ptdType));
         if(isa<ConstantArrayType>(ptdType))
         {
            if(argType->isReferenceType())
            {
               parm_attrs[key_loc_t("extent_known", SourceLocation())] = "1";
            }
            manageArray(cast<ConstantArrayType>(ptdType), false);
         }
         else
         {
            const auto suffix = argType->isPointerType() ? "*" : "&";
            const auto paramTypeRemTD = RemoveTypedef(ptdType);
            parmTypename = GetTypeNameCanonical(paramTypeRemTD, _PP) + suffix;
            parmOriginalTypename = GetTypeNameCanonical(argType, _PP);
            parmIncludePaths = getIncludePaths(ptdType);
         }
         const auto is_channel_if = parmTypename.find("ac_channel<") == 0 || parmTypename.find("stream<") == 0 ||
                                    parmTypename.find("hls::stream<") == 0;
         if(ifaceMode != "default")
         {
            if((ifaceMode != "ptrdefault" && ifaceMode != "none" && ifaceMode != "handshake" && ifaceMode != "valid" &&
                ifaceMode != "ovalid" && ifaceMode != "acknowledge" && ifaceMode != "fifo" && ifaceMode != "bus" &&
                ifaceMode != "m_axi" && ifaceMode != "axis") ||
               (is_channel_if && ifaceMode != "fifo" && ifaceMode != "axis"))
            {
               ReportError(ifaceModeReq->first.loc, "Invalid HLS interface mode");
               return;
            }
         }
         else
         {
            ifaceMode = is_channel_if ? "fifo" : "ptrdefault";
         }
      }
      else
      {
         const auto paramTypeRemTD = RemoveTypedef(argType);
         parmSizeInBytes = std::to_string(getInterfaceTypeSizeInBytes(parmDecl->getLocation(), paramTypeRemTD));
         parmTypename = GetTypeNameCanonical(paramTypeRemTD, _PP);
         parmOriginalTypename = GetTypeNameCanonical(argType, _PP);
         parmIncludePaths = getIncludePaths(argType);
         if(ifaceMode != "default")
         {
            if(ifaceMode != "default" && ifaceMode != "none" && ifaceMode != "handshake" && ifaceMode != "valid" &&
               ifaceMode != "ovalid" && ifaceMode != "acknowledge")
            {
               ReportError(ifaceModeReq->first.loc, "Invalid HLS interface mode");
               return;
            }
            if((argType->isBuiltinType() || argType->isEnumeralType()) && ifaceMode == "none")
            {
               ifaceMode = "default";
            }
         }
         else if(!argType->isBuiltinType() && !argType->isEnumeralType())
         {
            ifaceMode = "none";
         }
      }

      if(ifaceMode == "array" && parm_attrs.find(key_loc_t("elem_count", SourceLocation())) == parm_attrs.end())
      {
         ReportError(ifaceModeReq->first.loc, "HLS interface array element count missing");
         return;
      }

      parmTypename = removeSpaces(parmTypename);
      parmOriginalTypename = removeSpaces(parmOriginalTypename);
      if(parmOriginalTypename == "size_t")
      {
         parmIncludePaths = "stddef.h";
      }
      parmIncludePaths = removeSpaces(parmIncludePaths);

      LLVM_DEBUG(dbgs() << " MODE: " << ifaceMode << "\n");
      LLVM_DEBUG(dbgs() << " TYPE: " << parmTypename << "\n");
      LLVM_DEBUG(dbgs() << " ORIG: " << parmOriginalTypename << "\n");
      LLVM_DEBUG(dbgs() << " INCL: " << parmIncludePaths << "\n");
   }

 public:
   InterfaceHLSPragmaHandler(CompilerInstance& CI, PrintingPolicy& pp, int ParseAction,
                             std::map<std::string, func_attr_t>& func_attributes)
       : HLSPragmaAnalyzer(CI.getASTContext(), pp, func_attributes),
         HLSPragmaParser(),
         _CI(CI),
         _SM(CI.getASTContext().getSourceManager()),
         _parseAction(ParseAction)
   {
   }

   ~InterfaceHLSPragmaHandler() = default;

   void operator()(FunctionDecl* FD, const pragma_line_t& p) override
   {
      if(_parseAction & ParseAction_Analyze)
      {
         AnalyzeParameterInterface(FD, p);
         GetFuncAttr(FD).attrs.emplace(key_loc_t("inline", p.loc), "off");
      }

      if(_parseAction & ParseAction_Optimize)
      {
         // Try to avoid inlining on interfaced functions
         if(!FD->hasAttr<NoInlineAttr>())
         {
            FD->addAttr(NoInlineAttr::CreateImplicit(FD->getASTContext()));
            FD->dropAttr<AlwaysInlineAttr>();
         }
      }
   }

   void finalize(FunctionDecl* FD) override
   {
      if(_parseAction & ParseAction_Analyze)
      {
         if(isUnsupportedInterface(FD))
         {
            LLVM_DEBUG(dbgs() << " Skip variadic arguments or unexpandend parameter pack tempalte declaration\n");
            return;
         }
         auto& func_ifaces = GetFuncAttr(FD).ifaces;
         size_t idx = 0;
         // Prepend this pointer parameter to CXX class member declarations
         if(func_ifaces.parameters.find(THIS_PARAM_NAME) == func_ifaces.parameters.end() && hasThisParameter(FD))
         {
            LLVM_DEBUG(dbgs() << "PORT: " THIS_PARAM_NAME "\n");
            assert(isa<CXXMethodDecl>(FD) && "Expected CXX method declaration");
            assert(func_ifaces.bundles.find(THIS_PARAM_NAME) == func_ifaces.bundles.end() &&
                   "Expected no bundle for 'this'");

            auto& this_param = func_ifaces.parameters[THIS_PARAM_NAME];
            auto& this_iface = func_ifaces.bundles[THIS_PARAM_NAME];
            this_param[key_loc_t("port", SourceLocation())] = THIS_PARAM_NAME;
            this_param[key_loc_t("bundle", SourceLocation())] = THIS_PARAM_NAME;
            this_param[key_loc_t("index", SourceLocation())] = "0";
            const auto thisType =
#if PANDA_LLVM_CLANG_MAJOR >= 8
                dyn_cast<CXXMethodDecl>(FD)->getThisType();
#else
                dyn_cast<CXXMethodDecl>(FD)->getThisType(_CI.getASTContext());
#endif
            const auto ptdType = thisType->getPointeeType().IgnoreParens();
            const auto paramTypeRemTD = RemoveTypedef(ptdType);
            this_param[key_loc_t("size_in_bytes", SourceLocation())] =
                std::to_string(getSizeInBytes(FD->getLocation(), ptdType));
            this_param[key_loc_t("typename", SourceLocation())] = GetTypeNameCanonical(paramTypeRemTD, _PP) + "*";
            this_param[key_loc_t("original_typename", SourceLocation())] = GetTypeNameCanonical(thisType, _PP);
            this_param[key_loc_t("includes", SourceLocation())] = getIncludePaths(ptdType);

            this_iface[key_loc_t("name", SourceLocation())] = THIS_PARAM_NAME;
            this_iface[key_loc_t("mode", SourceLocation())] = "default";
            LLVM_DEBUG(dbgs() << " MODE: default\n");
            LLVM_DEBUG(dbgs() << " TYPE: " << this_param[key_loc_t("typename", SourceLocation())] << "\n");
            LLVM_DEBUG(dbgs() << " ORIG: " << this_param[key_loc_t("original_typename", SourceLocation())] << "\n");
            LLVM_DEBUG(dbgs() << " INCL: " << this_param[key_loc_t("includes", SourceLocation())] << "\n");
            ++idx;
         }
         for(auto par : FD->parameters())
         {
            ParmVarDecl* pdecl;
            if((pdecl = dyn_cast<ParmVarDecl>(par)))
            {
               const auto parName =
                   pdecl->getNameAsString().empty() ? ("P" + std::to_string(idx)) : pdecl->getNameAsString();

               if(func_ifaces.parameters.find(parName) == func_ifaces.parameters.end())
               {
                  pragma_line_t default_iface(nullptr, SourceLocation(), "interface", SourceLocation());
                  default_iface.attrs[key_loc_t("port", SourceLocation())] = parName;
                  default_iface.attrs[key_loc_t("mode", SourceLocation())] = "default";
                  AnalyzeParameterInterface(FD, default_iface);
               }
            }
            ++idx;
         }
      }
   }
   static const char* PragmaKeyword;
};
const std::map<std::string, std::string> InterfaceHLSPragmaHandler::_ifMapper = {
    {"ap_fifo", "fifo"},       {"ap_none", "none"},    {"ap_vld", "valid"},    {"ap_ovld", "ovalid"},
    {"ap_ack", "acknowledge"}, {"ap_hs", "handshake"}, {"ap_memory", "array"}, {"bram", ""}};
const char* InterfaceHLSPragmaHandler::PragmaKeyword = "interface";

class ArrayPartitionHLSPragmaHandler : public HLSPragmaAnalyzer, public HLSPragmaParser
{
   const std::string csroa_partition_func = "__bambu_csroa_partition__";

   bool assignOrReportError(Token& lhs, const Token& rhs, const char* errorMessage)
   {
      if(lhs.is(tok::unknown))
      {
         lhs = rhs;
         return true;
      }
      ReportError(rhs.getLocation(), errorMessage);
      return false;
   }

   bool expect(const Token& tok, tok::TokenKind kind, const char* errorMessage)
   {
      if(tok.is(kind))
      {
         return true;
      }
      ReportError(tok.getLocation(), errorMessage);
      return false;
   }

   bool parseQualifiedIdentifier(Preprocessor& PP, Token& tok, SmallVectorImpl<Token>& valueTokens,
                                 const char* firstTokenErrorMessage)
   {
      if(!tok.isOneOf(tok::identifier, tok::raw_identifier))
      {
         ReportError(tok.getLocation(), firstTokenErrorMessage);
         return false;
      }

      valueTokens.push_back(tok);
      for(;;)
      {
         PP.Lex(tok);
         if(!tok.is(tok::coloncolon))
         {
            return true;
         }

         valueTokens.push_back(tok);
         PP.Lex(tok);
         if(!tok.isOneOf(tok::identifier, tok::raw_identifier))
         {
            ReportError(tok.getLocation(), "Expect an identifier after `::` in `variable=` option");
            return false;
         }

         valueTokens.push_back(tok);
      }
   }

 public:
   ArrayPartitionHLSPragmaHandler(ASTContext& ctx, PrintingPolicy& pp,
                                  std::map<std::string, func_attr_t>& func_attributes)
       : HLSPragmaAnalyzer(ctx, pp, func_attributes), HLSPragmaParser()
   {
   }

   ~ArrayPartitionHLSPragmaHandler() = default;

   bool HandlePragma(Preprocessor& PP,
#if PANDA_LLVM_CLANG_MAJOR >= 9
                     PragmaIntroducer
#else
                     PragmaIntroducerKind
#endif
                         Introducer,
                     Token& PragmaTok, Token& ArrayPartitionTok) override
   {
      Token tok;
      Token factorTok;
      Token dimTok;
      Token typeTok;
      SmallVector<Token, 8> varToks;

      tok.startToken();
      factorTok.startToken();
      dimTok.startToken();
      typeTok.startToken();

      PP.Lex(tok);
      while(tok.isNot(tok::eod))
      {
         const auto id = PP.getSpelling(tok);
         if(iequals(id, "factor"))
         {
            PP.Lex(tok);
            if(!expect(tok, tok::equal, "Expect an equal after `factor` option"))
            {
               return false;
            }

            PP.Lex(tok);
            if(!expect(tok, tok::numeric_constant, "Expect a numeric constant after `factor=`"))
            {
               return false;
            }

            if(!assignOrReportError(factorTok, tok, "Already defined the `factor` option"))
            {
               return false;
            }

            PP.Lex(tok);
            continue;
         }
         else if(iequals(id, "dim"))
         {
            PP.Lex(tok);
            if(!expect(tok, tok::equal, "Expect an equal after `dim` option"))
            {
               return false;
            }

            PP.Lex(tok);
            if(!expect(tok, tok::numeric_constant, "Expect a numeric constant after `dim=` option"))
            {
               return false;
            }

            if(!assignOrReportError(dimTok, tok, "Already defined the `dim` option"))
            {
               return false;
            }

            PP.Lex(tok);
            continue;
         }
         else if(iequals(id, "type"))
         {
            PP.Lex(tok);
            if(!expect(tok, tok::equal, "Expect an equal after `type` option"))
            {
               return false;
            }

            PP.Lex(tok);
            if(!expect(tok, tok::identifier, "Expect cyclic/complete/block after `type=` option"))
            {
               return false;
            }

            if(!assignOrReportError(typeTok, tok, "Already defined the `type` option"))
            {
               return false;
            }

            PP.Lex(tok);
            continue;
         }
         else if(iequals(id, "complete") || iequals(id, "block") || iequals(id, "cyclic"))
         {
            if(!assignOrReportError(typeTok, tok, "Already defined the `type` option"))
            {
               return false;
            }

            PP.Lex(tok);
            continue;
         }
         else if(iequals(id, "variable"))
         {
            PP.Lex(tok);
            if(!expect(tok, tok::equal, "Expect an equal after variable="))
            {
               return false;
            }

            PP.Lex(tok);
            if(!varToks.empty())
            {
               ReportError(tok.getLocation(), "Already defined the `variable` option");
               return false;
            }

            if(!parseQualifiedIdentifier(PP, tok, varToks, "Expect an identifier after `variable=` option"))
            {
               return false;
            }

            continue;
         }
         else
         {
            ReportError(tok.getLocation(), "Unexpected token");
            return false;
         }
      }

      if(varToks.empty())
      {
         ReportError(tok.getLocation(), "Array partition pragma without a reference to a `variable` option");
         return false;
      }

      // If no type is specified, the default is complete
      if(typeTok.is(tok::unknown))
      {
         typeTok.setKind(tok::identifier);
         typeTok.setIdentifierInfo(PP.getIdentifierInfo("complete"));
      }

      const auto getTokenSpelling = [&PP](const Token& t) -> std::string {
         if(t.is(tok::identifier) && t.getIdentifierInfo())
         {
            return t.getIdentifierInfo()->getName().str();
         }
         return PP.getSpelling(t);
      };

      // If the type of the partitioning is "block" or "cyclic", a factor should be present
      const auto typeStr = getTokenSpelling(typeTok);
      if(factorTok.is(tok::unknown) && !iequals(typeStr, "complete"))
      {
         ReportError(tok.getLocation(), "Array partition pragma without a `factor` option");
         return false;
      }

      // If the dimension is not specified, the default is to partition the first dimension
      if(dimTok.is(tok::unknown))
      {
         dimTok.setKind(tok::numeric_constant);
         dimTok.setLength(1);
         dimTok.setLiteralData("1");
      }

      Token injectedTypeTok;
      injectedTypeTok.startToken();
      injectedTypeTok.setKind(tok::numeric_constant);
      injectedTypeTok.setLength(1);
      if(iequals(typeStr, "complete"))
      {
         injectedTypeTok.setLiteralData("0");
      }
      else if(iequals(typeStr, "block"))
      {
         injectedTypeTok.setLiteralData("1");
      }
      else if(iequals(typeStr, "cyclic"))
      {
         injectedTypeTok.setLiteralData("2");
      }
      else
      {
         ReportError(tok.getLocation(), "Expected a type of array partition (complete/block/cyclic)");
         return false;
      }

      Token injectedFactorTok;
      if(factorTok.is(tok::unknown))
      {
         injectedFactorTok.startToken();
         injectedFactorTok.setKind(tok::numeric_constant);
         injectedFactorTok.setLength(1);
         injectedFactorTok.setLiteralData("0");
      }
      else
      {
         injectedFactorTok = factorTok;
      }

      Token funcNameTok;
      funcNameTok.startToken();
      funcNameTok.setKind(tok::identifier);
      funcNameTok.setIdentifierInfo(PP.getIdentifierInfo(csroa_partition_func));

      Token commaTok;
      commaTok.startToken();
      commaTok.setKind(tok::comma);

      Token lParTok;
      lParTok.startToken();
      lParTok.setKind(tok::l_paren);

      Token rParTok;
      rParTok.startToken();
      rParTok.setKind(tok::r_paren);

      Token semiTok;
      semiTok.startToken();
      semiTok.setKind(tok::semi);

      llvm::SmallVector<Token, 18> Toks;
      Toks.push_back(funcNameTok);
      Toks.push_back(lParTok);
      Toks.append(varToks.begin(), varToks.end());
      Toks.push_back(commaTok);
      Toks.push_back(injectedTypeTok);
      Toks.push_back(commaTok);
      Toks.push_back(injectedFactorTok);
      Toks.push_back(commaTok);
      Toks.push_back(dimTok);
      Toks.push_back(rParTok);
      Toks.push_back(semiTok);

      for(Token& currentTok : Toks)
      {
#if PANDA_LLVM_CLANG_MAJOR >= 9
         currentTok.setFlag(Token::IsReinjected);
#endif
      }

      auto Buffer = make_unique<Token[]>(Toks.size());
      std::copy(Toks.begin(), Toks.end(), Buffer.get());

      PP.EnterTokenStream(std::move(Buffer), Toks.size(), true
#if PANDA_LLVM_CLANG_MAJOR >= 9
                          ,
                          /*IsReinject=*/false
#endif
      );

      LLVM_DEBUG({
         dbgs() << "ARRAY PARTITION\n";
         dbgs() << "  VAR     ";
         for(const auto& varTok : varToks)
         {
            dbgs() << getTokenSpelling(varTok);
         }
         dbgs() << "\n";
      });
      LLVM_DEBUG(dbgs() << "  TYPE    " << typeStr << "\n");
      LLVM_DEBUG(dbgs() << "  FACTOR  " << getTokenSpelling(injectedFactorTok) << "\n");
      LLVM_DEBUG(dbgs() << "  DIM     " << PP.getSpelling(dimTok) << "\n\n");

      return true;
   }

   static const char* PragmaKeyword;
};
const char* ArrayPartitionHLSPragmaHandler::PragmaKeyword = "array_partition";

class HLSASTConsumer : public ASTConsumer
{
   CompilerInstance& _CI;
   DiagnosticsEngine& _D;
   SourceManager& _SM;
   MangleContext* _MC;
   PrintingPolicy _PP;
   const std::string _archXML;
   const int _parseAction;
   const std::set<std::string> _topFunctionNames;

   std::list<pragma_line_t> _pragmas;
   std::set<const FunctionDecl*> _validatedTopFunctions;

   std::map<std::string, func_attr_t> _func_attributes;

   HLSPragmaHandler::HLSPragmaParserSet _parsers;

   std::map<std::string, std::shared_ptr<HLSPragmaAnalyzer>> _analyzers;

   inline void Report(const SourceLocation& loc, DiagnosticsEngine::Level level, StringRef msg) const
   {
      ::Report(_D, loc, level, msg);
   }
   inline void ReportError(const SourceLocation& loc, StringRef msg) const
   {
      ::Report(_D, loc, DiagnosticsEngine::Error, msg);
   }

   inline std::string MangledName(NamedDecl* FD) const
   {
      return ::MangledName(_MC, FD);
   }

   inline func_attr_t& GetFuncAttr(FunctionDecl* FD)
   {
      return ::GetFuncAttr(_func_attributes, _MC, FD);
   }

   bool isBefore(const SourceLocation& loc_a, const SourceLocation& loc_b) const
   {
      if(_SM.getFilename(loc_a) == _SM.getFilename(loc_b))
      {
         return loc_a < loc_b;
      }
      return false;
   }

   bool isSelectedTopFunction(const FunctionDecl* FD) const
   {
      return _topFunctionNames.find(FD->getNameAsString()) != _topFunctionNames.end() ||
             _topFunctionNames.find(FD->getQualifiedNameAsString()) != _topFunctionNames.end();
   }

   bool isAcOrApRecordType(const QualType& type) const
   {
      const auto* recordType = type->getAs<RecordType>();
      if(!recordType)
      {
         return false;
      }

      const auto* recordDecl = recordType->getDecl();
      const auto sourceFile = _SM.getPresumedLoc(recordDecl->getLocation(), false).getFilename();
      const auto filename = std::string(sourceFile ? sourceFile : "");
      if(filename.find("/ac_types/") != std::string::npos || filename.find("/ap_types/") != std::string::npos ||
         filename.find("ac_int.h") != std::string::npos || filename.find("ac_fixed.h") != std::string::npos ||
         filename.find("ac_float.h") != std::string::npos || filename.find("ac_complex.h") != std::string::npos ||
         filename.find("ac_channel.h") != std::string::npos || filename.find("ac_matrix.h") != std::string::npos ||
         filename.find("ap_int.h") != std::string::npos || filename.find("ap_fixed.h") != std::string::npos)
      {
         return true;
      }

      const auto* specializationDecl = dyn_cast<ClassTemplateSpecializationDecl>(recordDecl);
      if(!specializationDecl || !specializationDecl->getSpecializedTemplate())
      {
         return false;
      }
      const auto templateName = specializationDecl->getSpecializedTemplate()->getQualifiedNameAsString();
      return templateName.compare(0, 3, "ac_") == 0 || templateName.compare(0, 3, "ap_") == 0;
   }

   bool isUnsupportedTopAggregateType(const QualType& type) const
   {
      return type->isRecordType() && !isAcOrApRecordType(type);
   }

   bool validateTopFunctionSignature(FunctionDecl* FD)
   {
      if(!(_parseAction & ParseAction_Analyze) || !FD->hasBody() || !isSelectedTopFunction(FD) ||
         !_validatedTopFunctions.insert(FD->getCanonicalDecl()).second)
      {
         return true;
      }

      bool valid = true;
      if(isUnsupportedTopAggregateType(FD->getReturnType()))
      {
         ReportError(FD->getLocation(), "Top function returns an aggregate type by value; use a void top function with "
                                        "an output pointer or reference instead");
         valid = false;
      }
      for(const auto* parameter : FD->parameters())
      {
         if(isUnsupportedTopAggregateType(parameter->getType()))
         {
            ReportError(parameter->getLocation(), "Top function parameter is an aggregate type passed by value; use "
                                                  "a pointer or reference instead");
            valid = false;
         }
      }
      return valid;
   }

   void AnalyzePragma(FunctionDecl* FD, const pragma_line_t& p) const
   {
      auto analyzer_it = _analyzers.find(p.id);
      if(analyzer_it != _analyzers.end())
      {
         analyzer_it->second->operator()(FD, p);
      }
      else
      {
         Report(p.loc, DiagnosticsEngine::Level::Warning, "Unknown HLS pragma class");
      }
   }

   void AnalyzeFunctionDecl(FunctionDecl* FD)
   {
      auto fd_end = FD->getSourceRange().getEnd();
      if(FD->hasBody())
      {
         fd_end =
#if PANDA_LLVM_CLANG_MAJOR >= 7
             FD->getBody()->getEndLoc();
#else
             FD->getBody()->getLocEnd();
#endif
      }
      if(_SM.isInSystemHeader(fd_end) || FD->isImplicit() || FD->isInStdNamespace())
      {
         return;
      }
      if(FD->isDependentContext())
      {
         for(auto it = _pragmas.begin(); it != _pragmas.end();)
         {
            if(isBefore(it->loc, fd_end))
            {
               const auto analyzer_it = _analyzers.find(it->id);
               if(analyzer_it != _analyzers.end() && analyzer_it->second->allowDependentFunctionDecl())
               {
                  const pragma_line_t pragma_line = *it;
                  it = _pragmas.erase(it);
                  AnalyzePragma(FD, pragma_line);
               }
               else
               {
                  ++it;
               }
            }
            else if(_SM.getFilename(it->loc) == _SM.getFilename(fd_end))
            {
               break;
            }
            else
            {
               ++it;
            }
         }
         return;
      }
      if(!validateTopFunctionSignature(FD))
      {
         return;
      }
      LLVM_DEBUG({
         dbgs() << "Parse " << std::string(FD->Decl::getDeclKindName()) << ": " << FD->getDeclName().getAsString()
                << " - " << MangledName(FD) << "\n";
      });
      if(FD->isTemplateInstantiation())
      {
         const auto patternDecl = FD->getTemplateInstantiationPattern();
         assert(patternDecl && "Expected template pattern declaration");
         LLVM_DEBUG(dbgs() << "Import attributes from template pattern " << MangledName(patternDecl) << "\n");
         GetFuncAttr(FD) = GetFuncAttr(patternDecl);
      }
      for(auto it = _pragmas.begin(); it != _pragmas.end();)
      {
         if(isBefore(it->loc, fd_end))
         {
            const pragma_line_t pragma_line = *it;
            it = _pragmas.erase(it);
            LLVM_DEBUG({
               dbgs() << "  " << pragma_line.loc.printToString(_SM) << " " << pragma_line.id;
               for(auto& attr : pragma_line.attrs)
               {
                  dbgs() << " " << attr.first.id << (attr.second.size() ? ("=" + attr.second) : "");
               }
               dbgs() << "\n";
            });
            AnalyzePragma(FD, pragma_line);
         }
         else if(_SM.getFilename(it->loc) == _SM.getFilename(fd_end))
         {
            break;
         }
         else
         {
            ++it;
         }
      }
      if(FD->hasBody())
      {
         LLVM_DEBUG(dbgs() << "Finalize " << MangledName(FD) << "\n");
         for(auto& pa : _analyzers)
         {
            pa.second->finalize(FD);
         }
      }
   }

   void UpdateXML(const std::string& filename)
   {
      pugi::xml_document doc;
      if(std::ifstream(filename.c_str()).good())
      {
         pugi::xml_document e;
         pugi::xml_node n;
         auto result = e.load_file(filename.c_str());
         if(!result)
         {
            ReportError(SourceLocation(), "Error parsing architecutre XML file: " + std::string(result.description()));
            return;
         }
         if((n = e.child("module")))
         {
            for(auto& f : n)
            {
               func_attr_t func;
               std::string funcSymbol = f.attribute("symbol").value();
               if(funcSymbol.empty())
               {
                  ReportError(SourceLocation(), "Invalid architecture XML file: '" + filename + "'");
                  continue;
               }
               f >> func;
               _func_attributes[funcSymbol] = func;
            }
         }
      }

      auto funcs = doc.append_child("module");
      for(auto& id_func : _func_attributes)
      {
         auto func = funcs.append_child("function");
         func << id_func.second;
      }

      doc.save_file(filename.c_str(), "  ", pugi::format_indent | pugi::format_no_empty_element_tags);
   }

 public:
   HLSASTConsumer(CompilerInstance& CI, PrintingPolicy& pp, const std::string outdir, int _pa,
                  const std::set<std::string>& topFunctionNames)
       : _CI(CI),
         _D(CI.getASTContext().getDiagnostics()),
         _SM(CI.getASTContext().getSourceManager()),
         _MC(CI.getASTContext().createMangleContext()),
         _PP(pp),
         _archXML(outdir + "/architecture.xml"),
         _parseAction(_pa),
         _topFunctionNames(topFunctionNames)
   {
      auto& ctx = CI.getASTContext();
#define ADD_HANDLER(Name, ...)                                                                 \
   do                                                                                          \
   {                                                                                           \
      const auto _handler = std::make_shared<Name>(__VA_ARGS__);                               \
      _parsers[Name::PragmaKeyword] = std::static_pointer_cast<HLSPragmaParser>(_handler);     \
      _analyzers[Name::PragmaKeyword] = std::static_pointer_cast<HLSPragmaAnalyzer>(_handler); \
   } while(false)

      ADD_HANDLER(InterfaceHLSPragmaHandler, CI, _PP, _pa, _func_attributes);
      ADD_HANDLER(DataflowHLSPragmaHandler, ctx, _PP, _pa, _func_attributes);
      // Function pipelining needs ParseAction_Analyze, loop pipelining ParseAction_Optimize: the handler checks them
      ADD_HANDLER(PipelineHLSPragmaHandler, CI, _PP, _pa, _func_attributes);

      if(_pa & ParseAction_Analyze)
      {
         ADD_HANDLER(CacheHLSPragmaHandler, ctx, _PP, _func_attributes);
         ADD_HANDLER(BusHLSPragmaHandler, ctx, _PP, _func_attributes);
      }

      if(_pa & ParseAction_Optimize)
      {
         ADD_HANDLER(InlineHLSPragmaHandler, ctx, _PP, _func_attributes);
         ADD_HANDLER(UnrollHLSPragmaHandler, ctx, _PP, _func_attributes);
         ADD_HANDLER(ArrayPartitionHLSPragmaHandler, ctx, _PP, _func_attributes);
      }

#undef ADD_HANDLER

      LLVM_DEBUG(dbgs() << "Supported pragmas:\n");
#ifndef NDEBUG
      for(auto& it : _analyzers)
      {
         LLVM_DEBUG(dbgs() << " - " << it.first << "\n");
      }
#endif
   }

   ~HLSASTConsumer()
   {
      delete _MC;
   }

   void addPragmaHandler(Preprocessor& PP)
   {
      PP.AddPragmaHandler(new HLSPragmaHandler("HLS", _parsers, _pragmas));
      PP.AddPragmaHandler(new HLSPragmaHandler("hls", _parsers, _pragmas));
      PP.AddPragmaHandler(new HLSPragmaHandler("bambu", _parsers, _pragmas));
#if PANDA_LLVM_CLANG_MAJOR >= 9
      // #pragma HLS pipeline needs the token just before the pragma to tell a loop pragma from a function one
      const auto pipeline_it = _parsers.find(PipelineHLSPragmaHandler::PragmaKeyword);
      if(pipeline_it != _parsers.end())
      {
         const auto pipelineHandler = std::static_pointer_cast<PipelineHLSPragmaHandler>(pipeline_it->second);
         PP.setTokenWatcher([pipelineHandler](const Token& T) { pipelineHandler->TokenSeen(T); });
      }
#endif
   }

   bool HandleTopLevelDecl(DeclGroupRef DG) override
   {
      std::deque<Decl*> declQueue(DG.begin(), DG.end());
      while(declQueue.size())
      {
         auto decl = declQueue.front();
         declQueue.pop_front();
         if(auto FD = dyn_cast<FunctionDecl>(decl))
         {
            AnalyzeFunctionDecl(FD);
         }
         else if(auto FTD = dyn_cast<FunctionTemplateDecl>(decl))
         {
            AnalyzeFunctionDecl(FTD->getTemplatedDecl());
         }
         else if(auto CTD = dyn_cast<ClassTemplateDecl>(decl))
         {
            declQueue.push_back(CTD->getTemplatedDecl());
         }
         else if(auto CMD = dyn_cast<CXXMethodDecl>(decl))
         {
            AnalyzeFunctionDecl(CMD);
         }

         else if(isa<DeclContext>(decl))
         {
            auto declContext = cast<DeclContext>(decl);
            if(declContext->isStdNamespace())
               continue;
            declQueue.insert(declQueue.end(), declContext->decls_begin(), declContext->decls_end());
         }
      }
      return true;
   }

   void HandleInlineFunctionDefinition(FunctionDecl* FD) override
   {
      AnalyzeFunctionDecl(FD);
   }

   // void HandleTagDeclDefinition(TagDecl* FD) override
   // {
   //    for(auto d : FD->decls())
   //    {
   //       if(auto fd = dyn_cast<FunctionDecl>(d))
   //       {
   //          AnalyzeFunctionDecl(fd);
   //       }
   //    }
   // }

   // void HandleCXXImplicitFunctionInstantiation(FunctionDecl* FD) override
   // {
   //    AnalyzeFunctionDecl(FD);
   // }

   void HandleTranslationUnit(ASTContext& ctx) override
   {
      while(_pragmas.size())
      {
         const pragma_line_t p = _pragmas.front();
         _pragmas.pop_front();
         Report(p.loc, DiagnosticsEngine::Warning, "HLS pragma not associated to any decl");
      }

      if(_parseAction & ParseAction_Analyze)
      {
         UpdateXML(_archXML);
      }
   }
};

class EmptyASTConsumer : public ASTConsumer
{
 public:
   EmptyASTConsumer() = default;
};

namespace clang
{
   class ASTAnalyzer : public PluginASTAction
   {
      int _action;
      std::string _outdir;
      bool _cppflag;
      std::set<std::string> _topFunctionNames;

    protected:
      std::unique_ptr<ASTConsumer> CreateASTConsumer(CompilerInstance& CI, StringRef InFile) override
      {
         if(_action)
         {
            auto pp = PrintingPolicy(LangOptions());
            if(_cppflag)
            {
               pp.adjustForCPlusPlus();
            }
            auto pragmaConsumer = make_unique<HLSASTConsumer>(CI, pp, _outdir, _action, _topFunctionNames);
            pragmaConsumer->addPragmaHandler(CI.getPreprocessor());
            return pragmaConsumer;
         }
         return make_unique<EmptyASTConsumer>();
      }

      bool ParseArgs(const CompilerInstance& CI, const std::vector<std::string>& args) override
      {
         DiagnosticsEngine& D = CI.getDiagnostics();
         for(size_t i = 0, e = args.size(); i != e;)
         {
            auto& arg = args.at(i++);
            if(arg == "-action")
            {
               if(i >= e)
               {
                  D.Report(D.getCustomDiagID(DiagnosticsEngine::Error, "missing outputdir argument"));
                  return false;
               }
               const auto& action = args.at(i++);
               if(action == "analyze")
               {
                  _action |= ParseAction_Analyze;
               }
               else if(action == "optimize")
               {
                  _action |= ParseAction_Optimize;
               }
            }
            else if(arg == "-outputdir")
            {
               if(i >= e)
               {
                  D.Report(D.getCustomDiagID(DiagnosticsEngine::Error, "missing outputdir argument"));
                  return false;
               }
               _outdir = args.at(i++);
            }
            else if(arg == "-cppflag")
            {
               _cppflag = true;
            }
            else if(arg == "-top-fname")
            {
               if(i >= e)
               {
                  D.Report(D.getCustomDiagID(DiagnosticsEngine::Error, "missing top function name argument"));
                  return false;
               }
               const auto& topFunctionNames = args.at(i++);
               size_t begin = 0;
               while(begin <= topFunctionNames.size())
               {
                  const auto end = topFunctionNames.find(',', begin);
                  const auto topFunctionName = topFunctionNames.substr(begin, end - begin);
                  if(!topFunctionName.empty())
                  {
                     _topFunctionNames.insert(topFunctionName);
                  }
                  if(end == std::string::npos)
                  {
                     break;
                  }
                  begin = end + 1;
               }
            }
            else if(arg == "-help")
            {
               PrintHelp(errs());
               return true;
            }
         }

         if(_outdir.empty() && (_action & ParseAction_Analyze))
         {
            D.Report(D.getCustomDiagID(DiagnosticsEngine::Error, "Output directory not specified"));
         }
         return true;
      }

      void PrintHelp(raw_ostream& ros)
      {
         ros << "Help for ASTAnalyzer plugin:\n"
             << " -outputdir <directory>\n"
             << "   Directory where the architecture.xml file will be written\n"
             << " -cppflag\n"
             << "   Input source file is C++\n"
             << " -top-fname <function[,function...]>\n"
             << "   Check the selected top function signatures\n";
      }

      PluginASTAction::ActionType getActionType() override
      {
         return AddBeforeMainAction;
      }

    public:
      ASTAnalyzer() : _action(ParseAction_None), _outdir(""), _cppflag(false)
      {
      }
      ASTAnalyzer(const ASTAnalyzer& step) = delete;
      ASTAnalyzer& operator=(const ASTAnalyzer&) = delete;
   };

#ifdef _WIN32

   void initializeplugin_ASTAnalyzer()
   {
      static FrontendPluginRegistry::Add<ASTAnalyzer> X("ASTAnalyzer",
                                                        "Analyze Clang AST to retrieve information useful for PandA");
   }
#endif
} // namespace clang

#ifndef _WIN32
static FrontendPluginRegistry::Add<ASTAnalyzer> X("ASTAnalyzer",
                                                  "Analyze Clang AST to retrieve information useful for PandA");
#endif
