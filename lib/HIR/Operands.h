//===- Operands.h - What a node refers to -----------------------*- C++ -*-===//
#pragma once

#include "HIR/HIR.h"

namespace lamvil::hir {
// Calls `f` for each operand of `n` that is not None.
template <class F> void forEachOperand(const Body &b, const Node &n, F f) {
  auto visit = [&](auto... operands) { ((operands != NodeId::None ? f(operands) : void()), ...); };
  auto visitAll = [&](std::span<const NodeId> list) {
    for (NodeId e : list)
      visit(e);
  };
  switch (n.kind) {
  case NodeKind::Construct:
    return visitAll(b.argsOf(n));
  case NodeKind::Call:
  case NodeKind::Try:
    visit(n.a);
    return visitAll(b.list(n));
  case NodeKind::BuiltinCall:
  case NodeKind::Block:
    return visitAll(b.list(n));
  case NodeKind::Handler: {
    const HandlerInfo &h = b.handlers[uint32_t(n.a)];
    return visit(h.init, h.block);
  }
  case NodeKind::InitList:
    for (const Init &i : b.initsOf(n))
      visit(i.value);
    return;
  case NodeKind::New: {
    const NewInfo &i = b.news[uint32_t(n.a)];
    visitAll(i.placement);
    return visit(i.count, i.init, i.filler);
  }
  case NodeKind::Await: {
    const AwaitInfo &i = b.awaits[uint32_t(n.a)];
    return visit(i.awaiter, i.ready, i.suspend, i.resume);
  }
  case NodeKind::CoroutineBody: {
    const Coroutine &c = *b.coroutine;
    visitAll(c.placement), visitAll(c.params);
    visit(c.failure, c.promise_declaration, c.return_object, c.result, c.initial_suspend);
    return visit(n.a, c.fallthrough, c.unhandled_exception, c.final_suspend);
  }
  case NodeKind::Asm:
    for (std::span<AsmOperand> operands : {b.assembly[uint32_t(n.a)].outputs, b.assembly[uint32_t(n.a)].inputs})
      for (const AsmOperand &o : operands)
        visit(o.value);
    return;
  case NodeKind::Declare:
    return visit(n.a, n.b);
  case NodeKind::Conditional:
  case NodeKind::If:
  case NodeKind::Update:
    return visit(n.a, n.b, n.c);
  case NodeKind::For:
    return visit(n.a, n.b, n.c, n.d);
  case NodeKind::AdjustPointer:
    return visit(n.a, n.c);
  case NodeKind::Element:
  case NodeKind::MakeComplex:
  case NodeKind::Mul:
  case NodeKind::Div:
  case NodeKind::Rem:
  case NodeKind::Add:
  case NodeKind::Sub:
  case NodeKind::Shl:
  case NodeKind::Shr:
  case NodeKind::And:
  case NodeKind::Xor:
  case NodeKind::Or:
  case NodeKind::Less:
  case NodeKind::Greater:
  case NodeKind::LessEqual:
  case NodeKind::GreaterEqual:
  case NodeKind::Equal:
  case NodeKind::NotEqual:
  case NodeKind::PointerAdd:
  case NodeKind::PointerDiff:
  case NodeKind::LogicalAnd:
  case NodeKind::LogicalOr:
  case NodeKind::ConditionalOrValue:
  case NodeKind::Comma:
  case NodeKind::Assign:
  case NodeKind::StatementExpr:
  case NodeKind::MemberAccess:
  case NodeKind::ThreeWay:
  case NodeKind::While:
  case NodeKind::Do:
  case NodeKind::LoopBody:
  case NodeKind::Switch:
  case NodeKind::Initialize:
    return visit(n.a, n.b);
  case NodeKind::Load:
  case NodeKind::Decay:
  case NodeKind::Cast:
  case NodeKind::BitCast:
  case NodeKind::Splat:
  case NodeKind::ToUnion:
  case NodeKind::AddressOf:
  case NodeKind::Deref:
  case NodeKind::Member:
  case NodeKind::Neg:
  case NodeKind::Not:
  case NodeKind::LogicalNot:
  case NodeKind::Real:
  case NodeKind::Imag:
  case NodeKind::Conj:
  case NodeKind::VAArg:
  case NodeKind::CompoundLiteral:
  case NodeKind::Fill:
  case NodeKind::FullExpr:
  case NodeKind::ToBase:
  case NodeKind::ToDerived:
  case NodeKind::MemberCallee:
  case NodeKind::AdjustMemberPointer:
  case NodeKind::Throw:
  case NodeKind::Delete:
  case NodeKind::Destroy:
  case NodeKind::TypeInfoOf:
  case NodeKind::DynamicCast:
  case NodeKind::Case:
  case NodeKind::LabelStatement:
  case NodeKind::IndirectGoto:
  case NodeKind::Return:
  case NodeKind::DestroyLater:
  case NodeKind::GuardedInit:
  case NodeKind::CoReturn:
    return visit(n.a);
  // No operands, or an owner that visits them.
  case NodeKind::IntConst:
  case NodeKind::FloatConst:
  case NodeKind::String:
  case NodeKind::Opaque:
  case NodeKind::DeclRef:
  case NodeKind::MemberConstant:
  case NodeKind::VirtualCallee:
  case NodeKind::LabelAddress:
  case NodeKind::OverloadSet:
  case NodeKind::BracedList:
  case NodeKind::Designator:
  case NodeKind::VTableAddress:
  case NodeKind::Null:
  case NodeKind::ForScope:
  case NodeKind::Goto:
  case NodeKind::Break:
  case NodeKind::Continue:
  case NodeKind::Unreachable:
  case NodeKind::SetVPtrs:
    return;
  }
}
} // namespace lamvil::hir
