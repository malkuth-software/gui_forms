// The gui_forms plugin's cast pass (cast_pass.hpp; STXC B3, gate G3).

#include "cast_pass.hpp"

#include "clang/AST/Decl.h"
#include "clang/AST/Expr.h"
#include "clang/AST/ExprCXX.h"
#include "clang/AST/ParentMapContext.h"
#include "clang/AST/RecursiveASTVisitor.h"
#include "clang/AST/Type.h"
#include "clang/Basic/SourceManager.h"
#include "llvm/ADT/SmallString.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/Support/FileSystem.h"

#include <map>
#include <set>
#include <string>
#include <vector>

namespace gui_forms_plugin {

namespace {

// char8_t, char16_t, char32_t and wchar_t: character types that may not
// read another type's objects, nor be read through another type.
bool character_unit(const clang::QualType type) {
    const clang::BuiltinType* builtin = (*type).getAs<clang::BuiltinType>();
    if (builtin == nullptr) {
        return false;
    }
    switch ((*builtin).getKind()) {
    case clang::BuiltinType::Char8:
    case clang::BuiltinType::Char16:
    case clang::BuiltinType::Char32:
    case clang::BuiltinType::WChar_S:
    case clang::BuiltinType::WChar_U:
        return true;
    default:
        return false;
    }
}

bool in_standard_library(const clang::Decl& declaration);

// char, unsigned char and std::byte, through which any object may be read.
bool byte_type(const clang::QualType type) {
    const clang::BuiltinType* builtin = (*type).getAs<clang::BuiltinType>();
    if (builtin != nullptr) {
        const clang::BuiltinType::Kind kind = (*builtin).getKind();
        const bool plain = kind == clang::BuiltinType::Char_S || kind == clang::BuiltinType::Char_U ||
                           kind == clang::BuiltinType::UChar;
        return plain;
    }
    const clang::TagDecl* tag = (*type).getAsTagDecl();
    if (tag == nullptr) {
        return false;
    }
    const bool standard_byte = in_standard_library(*tag) && (*tag).getName() == "byte";
    return standard_byte;
}

// Whether `declaration` belongs to the standard library: declared in std
// (or an inline namespace of it, libc++'s std::__1), directly or as a
// member of a class there. Decl::isInStdNamespace looks at the immediate
// context only, which misses members such as a constructor of
// std::basic_string_view.
bool in_standard_library(const clang::Decl& declaration) {
    const clang::DeclContext* context = declaration.getDeclContext();
    while (context != nullptr && !(*context).isFileContext()) {
        context = (*context).getParent();
    }
    if (context == nullptr || !(*context).isNamespace()) {
        return false;
    }
    return (*context).isStdNamespace();
}

// The standard library's byte copies and compares, which read bytes, not
// objects of the pointee type.
bool byte_function(const clang::FunctionDecl& function) {
    if (!function.getDeclName().isIdentifier()) {
        return false;
    }
    const llvm::StringRef name = function.getName();
    const bool bytes = name == "memcpy" || name == "memmove" || name == "memcmp" || name == "memset" ||
                       name == "__builtin_memcpy" || name == "__builtin_memmove" || name == "__builtin_memcmp" ||
                       name == "__builtin_memset";
    return bytes;
}

class CastChecker final : public clang::RecursiveASTVisitor<CastChecker> {
public:
    CastChecker(clang::ASTContext& context, clang::DiagnosticsEngine& diagnostics,
                const std::vector<std::string>& directories, const std::vector<std::string>& skipped)
        : context_(context), sources_(context.getSourceManager()), diagnostics_(diagnostics),
          directories_(directories), skipped_(skipped),
          aliasing_(diagnostics.getCustomDiagID(
              clang::DiagnosticsEngine::Error,
              "this cast reads %0 objects as %1 in place, which the aliasing rule forbids (STXC G3); copy the "
              "units, or view bytes with stxlib::byte_view")),
          constness_(diagnostics.getCustomDiagID(
              clang::DiagnosticsEngine::Error,
              "this cast removes const and the result is written through (STXC G3); take a mutable reference "
              "from the owner instead")) {}

    bool shouldVisitTemplateInstantiations() const { return true; }

    bool VisitCXXReinterpretCastExpr(clang::CXXReinterpretCastExpr* cast) {
        check_aliasing(*cast);
        return true;
    }

    bool VisitCXXConstCastExpr(clang::CXXConstCastExpr* cast) {
        check_constness(*cast);
        return true;
    }

    bool VisitCStyleCastExpr(clang::CStyleCastExpr* cast) {
        const clang::CastKind kind = (*cast).getCastKind();
        if (kind == clang::CK_BitCast || kind == clang::CK_LValueBitCast) {
            check_aliasing(*cast);
        }
        if (kind == clang::CK_NoOp) {
            check_constness(*cast);
        }
        return true;
    }

private:
    // Whether the cast is written in a first-party file.
    bool first_party(const clang::SourceLocation location) {
        const clang::SourceLocation spelled = sources_.getExpansionLoc(location);
        const clang::FileID file = sources_.getFileID(spelled);
        const std::map<unsigned, bool>::const_iterator known = files_.find(file.getHashValue());
        if (known != files_.end()) {
            return (*known).second;
        }
        bool inside = false;
        const clang::PresumedLoc presumed = sources_.getPresumedLoc(spelled);
        if (presumed.isValid()) {
            llvm::SmallString<256> real;
            if (!llvm::sys::fs::real_path(presumed.getFilename(), real)) {
                const llvm::StringRef path(real);
                for (const std::string& directory : directories_) {
                    if (path.starts_with(directory)) {
                        inside = true;
                    }
                }
                for (const std::string& directory : skipped_) {
                    if (path.starts_with(directory)) {
                        inside = false;
                    }
                }
            }
        }
        files_[file.getHashValue()] = inside;
        return inside;
    }

    // The node that uses the expression's value: parentheses and implicit
    // conversions are skipped.
    clang::DynTypedNode user_of(const clang::Expr& expression, const clang::Expr*& used) {
        used = &expression;
        clang::DynTypedNodeList parents = context_.getParents(expression);
        unsigned steps = 0U;
        while (parents.size() == 1U && steps < 64U) {
            const clang::DynTypedNode parent = parents[0];
            const clang::Expr* wrapper = parent.get<clang::Expr>();
            if (wrapper == nullptr || !(llvm::isa<clang::ParenExpr>(wrapper) || llvm::isa<clang::ImplicitCastExpr>(wrapper))) {
                return parent;
            }
            used = wrapper;
            parents = context_.getParents(*wrapper);
            ++steps;
        }
        return clang::DynTypedNode();
    }

    // A function whose body reads its arguments as typed: the standard
    // library (apart from the byte functions) or a first-party function. A
    // foreign interface's (a system header outside std) is not provable.
    bool reading_callee(const clang::FunctionDecl* function) {
        if (function == nullptr) {
            return false;
        }
        if (in_standard_library(*function)) {
            return !byte_function(*function);
        }
        if (byte_function(*function)) {
            return false;
        }
        const bool foreign = sources_.isInSystemHeader((*function).getLocation());
        return !foreign;
    }

    // Whether the cast's pointer result is read or written in place: at
    // once, or through a local variable the cast initialises (each use of
    // the variable in its function is judged the same way). A pointer kept
    // anywhere else (a member, a global, a returned value) is not followed.
    bool accessed_in_place(const clang::Expr& cast) {
        const clang::Expr* used = nullptr;
        const clang::DynTypedNode user = user_of(cast, used);
        if (const clang::VarDecl* variable = user.get<clang::VarDecl>()) {
            return variable_accessed((*variable), used);
        }
        return use_accessed(user, used);
    }

    // Whether a local pointer variable initialised by the cast is read or
    // written in place anywhere in its function.
    bool variable_accessed(const clang::VarDecl& variable, const clang::Expr* initialiser) {
        if (!variable.isLocalVarDecl() || variable.getInit() == nullptr) {
            return false;
        }
        if ((*variable.getInit()).IgnoreParenImpCasts() != (*initialiser).IgnoreParenImpCasts()) {
            return false;
        }
        const clang::FunctionDecl* function = llvm::dyn_cast_or_null<clang::FunctionDecl>(
            variable.getParentFunctionOrMethod());
        if (function == nullptr || !(*function).hasBody()) {
            return false;
        }
        VariableUses uses(variable);
        uses.TraverseStmt((*function).getBody());
        for (const clang::DeclRefExpr* reference : uses.references) {
            const clang::Expr* used = nullptr;
            const clang::DynTypedNode user = user_of(*reference, used);
            if (use_accessed(user, used)) {
                return true;
            }
        }
        return false;
    }

    // The references to one variable in a body.
    class VariableUses final : public clang::RecursiveASTVisitor<VariableUses> {
    public:
        explicit VariableUses(const clang::VarDecl& variable) : variable_(variable) {}
        bool VisitDeclRefExpr(clang::DeclRefExpr* reference) {
            if ((*reference).getDecl() == &variable_) {
                references.push_back(reference);
            }
            return true;
        }
        std::vector<const clang::DeclRefExpr*> references;

    private:
        const clang::VarDecl& variable_;
    };

    // Whether `user`, the node using the pointer value `used`, reads or
    // writes the pointee in place.
    bool use_accessed(const clang::DynTypedNode& user, const clang::Expr* used) {
        if (const clang::UnaryOperator* unary = user.get<clang::UnaryOperator>()) {
            return (*unary).getOpcode() == clang::UO_Deref;
        }
        if (const clang::ArraySubscriptExpr* subscript = user.get<clang::ArraySubscriptExpr>()) {
            return (*subscript).getBase() == used;
        }
        if (const clang::MemberExpr* member = user.get<clang::MemberExpr>()) {
            return (*member).isArrow() && (*member).getBase() == used;
        }
        if (const clang::CXXConstructExpr* construction = user.get<clang::CXXConstructExpr>()) {
            return reading_callee((*construction).getConstructor());
        }
        if (const clang::CallExpr* call = user.get<clang::CallExpr>()) {
            if ((*call).getCallee() == used) {
                return false;
            }
            return reading_callee((*call).getDirectCallee());
        }
        return false;
    }

    void check_aliasing(const clang::ExplicitCastExpr& cast) {
        if (cast.isTypeDependent() || cast.isValueDependent()) {
            return;
        }
        const clang::Expr* operand = cast.getSubExpr();
        if (operand == nullptr || (*operand).isTypeDependent()) {
            return;
        }
        clang::QualType source;
        clang::QualType target;
        const bool reference = cast.getCastKind() == clang::CK_LValueBitCast || (*cast.getType()).isReferenceType() ||
                               (cast.isGLValue() && !(*cast.getType()).isPointerType());
        if (reference) {
            source = (*operand).getType();
            target = cast.getType().getNonReferenceType();
        } else {
            if (!(*cast.getType()).isPointerType() || !(*(*operand).getType()).isPointerType()) {
                return;
            }
            source = (*(*operand).getType()).getPointeeType();
            target = (*cast.getType()).getPointeeType();
        }
        source = context_.getCanonicalType(source).getUnqualifiedType();
        target = context_.getCanonicalType(target).getUnqualifiedType();
        if (source.isNull() || target.isNull() || source == target) {
            return;
        }
        if ((*source).isVoidType() || (*target).isVoidType() || (*source).isIncompleteType()) {
            return;
        }
        if (byte_type(target)) {
            return;
        }
        if (!character_unit(source) && !character_unit(target)) {
            return;
        }
        if (!first_party(cast.getBeginLoc())) {
            return;
        }
        if (!reference && !accessed_in_place(cast)) {
            return;
        }
        if (!seen_.insert(sources_.getExpansionLoc(cast.getBeginLoc()).getRawEncoding()).second) {
            return;
        }
        diagnostics_.Report(cast.getBeginLoc(), aliasing_) << source << target;
    }

    // Whether `expression` is written at once: the left side of an
    // assignment or compound assignment, or incremented or decremented.
    bool written(const clang::Expr& expression) {
        const clang::Expr* used = nullptr;
        const clang::DynTypedNode user = user_of(expression, used);
        if (const clang::BinaryOperator* binary = user.get<clang::BinaryOperator>()) {
            return (*binary).isAssignmentOp() && (*binary).getLHS() == used;
        }
        if (const clang::UnaryOperator* unary = user.get<clang::UnaryOperator>()) {
            return (*unary).isIncrementDecrementOp();
        }
        if (const clang::CXXOperatorCallExpr* call = user.get<clang::CXXOperatorCallExpr>()) {
            return (*call).isAssignmentOp() && (*call).getNumArgs() > 0U && (*call).getArg(0) == used;
        }
        return false;
    }

    void check_constness(const clang::ExplicitCastExpr& cast) {
        if (cast.isTypeDependent() || cast.isValueDependent()) {
            return;
        }
        const clang::Expr* operand = cast.getSubExpr();
        if (operand == nullptr || (*operand).isTypeDependent()) {
            return;
        }
        const clang::QualType result = cast.getType();
        bool removes = false;
        bool place_is_cast = false;
        if ((*result).isPointerType() && (*(*operand).getType()).isPointerType()) {
            removes = (*(*operand).getType()).getPointeeType().isConstQualified() &&
                      !(*result).getPointeeType().isConstQualified();
        } else if ((*result).isReferenceType() || cast.isGLValue()) {
            removes = (*operand).getType().isConstQualified() && !result.getNonReferenceType().isConstQualified();
            place_is_cast = true;
        }
        if (!removes) {
            return;
        }
        if (!first_party(cast.getBeginLoc())) {
            return;
        }
        bool write = false;
        if (place_is_cast) {
            write = written(cast);
            const clang::Expr* used = nullptr;
            const clang::DynTypedNode user = user_of(cast, used);
            const clang::MemberExpr* member = user.get<clang::MemberExpr>();
            if (!write && member != nullptr && !(*member).isArrow()) {
                write = written(*member);
            }
        } else {
            const clang::Expr* used = nullptr;
            const clang::DynTypedNode user = user_of(cast, used);
            const clang::UnaryOperator* unary = user.get<clang::UnaryOperator>();
            const clang::ArraySubscriptExpr* subscript = user.get<clang::ArraySubscriptExpr>();
            const clang::MemberExpr* member = user.get<clang::MemberExpr>();
            if (unary != nullptr && (*unary).getOpcode() == clang::UO_Deref) {
                write = written(*unary);
            }
            if (subscript != nullptr && (*subscript).getBase() == used) {
                write = written(*subscript);
            }
            if (member != nullptr && (*member).isArrow()) {
                write = written(*member);
            }
        }
        if (!write) {
            return;
        }
        if (!seen_.insert(sources_.getExpansionLoc(cast.getBeginLoc()).getRawEncoding()).second) {
            return;
        }
        diagnostics_.Report(cast.getBeginLoc(), constness_);
    }

    clang::ASTContext& context_;
    const clang::SourceManager& sources_;
    clang::DiagnosticsEngine& diagnostics_;
    const std::vector<std::string>& directories_;
    const std::vector<std::string>& skipped_;
    unsigned aliasing_;
    unsigned constness_;
    std::map<unsigned, bool> files_;
    std::set<clang::SourceLocation::UIntTy> seen_;
};

} // namespace

void check_casts(clang::ASTContext& context, clang::DiagnosticsEngine& diagnostics,
                 const std::vector<std::string>& directories, const std::vector<std::string>& skipped) {
    if (directories.empty()) {
        return;
    }
    CastChecker checker(context, diagnostics, directories, skipped);
    checker.TraverseDecl(context.getTranslationUnitDecl());
}

} // namespace gui_forms_plugin
