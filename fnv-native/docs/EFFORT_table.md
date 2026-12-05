| address | port | decomp lines | port lines | port lines changed | categories | auto |
|---|---|---:|---:|---:|---|:-:|
| 0x00476930 | NiMatrix3::GetRow | 6 | inline | - | raw_offset | A |
| 0x004D9AE0 | NiMatrix3::operator== | 12 | 8 | 6 | clean | A |
| 0x0043F8D0 | NiMatrix3::operator* | 14 | 9 | 7 | clean | A |
| 0x004768C0 | NiMatrix3::Transpose | 5 | 8 | 7 | clean | A |
| 0x0043F850 | NiMatrix3::MakeYRotation | 7 | 8 | 6 | asm_helper, exe_bound_call | A |
| 0x004168A0 | NiMatrix3::MakeRotation | 12 | 18 | 17 | asm_helper, placeholder_local_struct | P |
| 0x004B46A0 | NiMatrix3::Inverse | 19 | 21 | 19 | exe_data, exe_bound_call, odr_duplicate | P |
| 0x0062C250 | NiTransform::operator* | 7 | 8 | 7 | misnamed_fold | M |
| 0x004b4880 | NiTransform::Invert | 6 | 6 | 2 | misnamed_fold | M |
| 0x00524ac0 | NiMatrix3::MakeXRotation | 8 | inline | - | asm_helper, file_macro | A |
| 0x004a0c90 | NiMatrix3::MakeZRotation | 14 | inline | - | raw_offset, asm_helper | A |
| 0x004b4500 | NiMatrix3::operator*(NiPoint3) | 4 | 6 | 4 | clean | A |
| 0x00a59980 | NiMatrix3::EigenSolveSymmetric | 24 | 12 | 10 | clean | A |
| 0x00a58510 | NiACos | 11 | 6 | 4 | exe_data, crt_redecl | A |
| 0x00a598a0 | NiMatrix3::Snap | 20 | 7 | 5 | exe_data, msvc_callconv, free_fn_for_member | P |
| 0x00a582f0 | NiMatrix3::TransformVertices | 7 | 12 | 10 | free_fn_for_member | A |
| 0x00a588a0 | NiMatrix3::TransposeTimes | 14 | 9 | 7 | clean | A |
| 0x00a59660 | NiMatrix3::FromEulerAnglesZXY | 39 | 8 | 6 | placeholder_type, asm_helper, scratch_reinterpret | M |
| 0x00a58550 | NiMatrix3::ExtractAngleAndAxis | 49 | 44 | 37 | placeholder_type | P |
| 0x00a58990 | NiMatrix3::Tridiagonal | 43 | 26 | 19 | clean | A |
| 0x00a592c0 | NiMatrix3::ToEulerAnglesXYZ | 27 | 21 | 10 | exe_data, file_static_copy | A |
| 0x00a59540 | NiMatrix3::FromEulerAnglesXYZ | 42 | 8 | 6 | placeholder_type, asm_helper, scratch_reinterpret | M |
| 0x00a59780 | NiMatrix3::FromEulerAnglesZYX | 40 | 8 | 6 | placeholder_type, asm_helper, scratch_reinterpret | M |
| 0x00a58b00 | NiMatrix3::QLAlgorithm | 153 | 147 | 44 | clean | A |
| 0x00a59a30 | NiMatrix3::LoadBinary | 9 | 6 | 4 | placeholder_type, raw_offset, fn_pointer_layout | M |
| 0x00a59a90 | NiMatrix3::SaveBinary | 12 | 7 | 5 | placeholder_type, raw_offset, fn_pointer_layout | M |
| 0x00a598f0 | NiMatrix3::GetViewerString | 7 | 9 | 8 | crt_redecl, uint_size | A |
| 0x00457990 | NiPoint3::Length | 4 | 1 | 1 | exe_bound_call, misnamed | A |
| 0x00457910 | NiPoint3::Unitize | 19 | 17 | 10 | misnamed, exe_data | P |
| 0x0053d1a0 | NiPoint3::UnitCross | 12 | 11 | 8 | misnamed, exe_data | P |
| 0x0053d280 | NiPoint3 (inline in UnitCross) | 5 | 6 | 5 | misnamed | A |
| 0x00a7e960 | NiPoint3::UnitizeVectors | 34 | 29 | 19 | exe_data, type_pun | P |
| 0x00a59b50 | BuildSqrtTable | 16 | 12 | 8 | type_pun, hardcoded_size, exe_bound_call | P |
| 0x00a59af0 | NiPoint3::GetViewerString | 7 | 7 | 4 | crt_redecl, msvc_callconv | A |
| 0x004a3760 | operator*(float, NiPoint3) | 5 | 1 | 1 | misnamed_fold | M |
| 0x00a86bf0 | NiTransform::MakeIdentity | 6 | 6 | 1 | misnamed | A |
| 0x00a86c30 | NiTransform::operator!= | 12 | 4 | 2 | msvc_callconv, free_fn_for_member | P |
| 0x00a86c80 | NiTransform::LoadBinary | 6 | 6 | 4 | stream_layout | P |
| 0x00a86cd0 | NiTransform::SaveBinary | 6 | 6 | 4 | stream_layout | P |
| 0x00a811f0 | NiFastATan2 | 37 | 40 | 10 | exe_data | A |
| 0x00438b90 | BSSimpleArray::ShouldGrow | 6 | 1 | 1 | raw_offset, placeholder_type, lp64_break | M |
| 0x009a3910 | BSSimpleArray::GetNewSizeForGrow | 4 | 3 | 1 | placeholder_type | P |
| 0x006f3170 | BSSimpleArray::ShouldShrink | 14 | 6 | 4 | raw_offset, placeholder_type, lp64_break, original_bug | M |
| 0x00869600 | BSSimpleArray::GetNewSizeForShrink | 5 | 3 | 1 | raw_offset, placeholder_type, lp64_break | M |
| 0x0096ad30 | NiTArray::SetSize | 35 | 32 | 14 | clean | A |
| 0x0096ae90 | NiTArray::SetAt | 20 | 19 | 8 | clean | A |
| 0x00470000 | NiTArray::SetAtGrow | 8 | 7 | 5 | clean | A |
| 0x00869260 | NiTArray::RemoveAt | 13 | 12 | 8 | template_specialization | A |
| 0x004dffa0 | NiTArray::RemoveAll | 9 | 7 | 3 | template_specialization | A |
| 0x006cf4c0 | BSSimpleArray::Add | 7 | 7 | 5 | placeholder_type, raw_offset, hardcoded_size, per_instantiation | M |
| 0x006dc590 | BSSimpleArray::_ReallocateBuffer | 24 | 22 | 9 | placeholder_type, vtable_slot_call, per_instantiation | M |
| 0x006dc6e0 | BSSimpleArray::_MoveItems | 18 | 26 | 16 | placeholder_type, hardcoded_size, per_instantiation, relocation | M |
| 0x006cf9d0 | BSSimpleArray ctor | 4 | inline | - | manual_vtable_store, placeholder_type, per_instantiation | M |
| **total** | 53 functions | **947** | **713** | **408** | | |

Automation: A = 26, M = 15, P = 12  (A: a converter can do it, P: converter + review, M: manual rewrite)
