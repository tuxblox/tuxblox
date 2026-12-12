use super::*;

impl BodyLowering<'_> {
    pub(super) fn call(
        &mut self,
        explicit_signature: Option<&u64>,
        callee: &u64,
        args: &[u64],
        record: &llvm_bitcode::bitcode::Record,
        fields: &[u64],
    ) -> Result<Lowered, TranslateError> {
        let (ty, kind) = {
            let callee = self.table.operand_id(*callee)?;
            let signature = match self.types[self.table.values[callee].ty] {
                DecodedType::Pointer { pointee, .. } => pointee,
                _ => self.table.values[callee].ty,
            };
            if let Some(explicit) = explicit_signature
                && type_reference(Some(explicit), self.types.len())? != signature
            {
                return Err(semantic(
                    "LLVM call's explicit type does not match its target",
                ));
            }
            let DecodedType::Function { result, parameters } = &self.types[signature] else {
                return Err(semantic("LLVM call target is not a function"));
            };
            let name = self
                .names
                .get(&callee)
                .ok_or_else(|| semantic("LLVM call target has no name"))?
                .clone();
            // `llvm.memcpy` declares byte pointers, so its
            // arguments never match the declaration by type. Metal
            // reaches it by assigning one whole structure, which
            // is a load and a store of that structure.
            if name.starts_with("llvm.memcpy.") {
                // Older LLVM spells an alignment between the
                // length and the volatile flag; both forms end
                // with markers this lowering does not need.
                let [destination, source, length, ..] = args else {
                    return Err(semantic("llvm.memcpy has unexpected operands"));
                };
                let destination_id = self.table.operand_id(*destination)?;
                let source_id = self.table.operand_id(*source)?;
                let (into, destination) =
                    self.copied_pointer(*destination, destination_id, record, fields)?;
                let (from, source) = self.copied_pointer(*source, source_id, record, fields)?;
                if into != from {
                    return Err(semantic("llvm.memcpy copies between two different types"));
                }
                let copied = ir_type(into, self.types)?;
                let (size, _) = layout(&copied)?;
                let bytes = self
                    .table
                    .integer(self.table.operand_id(*length)?, self.types)?;
                if bytes != u64::from(size) {
                    return Err(semantic(
                        "llvm.memcpy length is not one whole value of the copied type",
                    ));
                }
                let loaded = emit(
                    &mut self.function,
                    &mut self.instructions,
                    copied,
                    InstructionKind::Load { pointer: source },
                );
                self.instructions.push(Instruction {
                    result: None,
                    kind: InstructionKind::Store {
                        pointer: destination,
                        value: loaded,
                    },
                });
                return Ok(Lowered::Done);
            }
            // Metal reaches `llvm.memset` by initialising a local
            // array to zero, which is a store of a zero value.
            // Any other fill pattern would have to be spelled
            // byte by byte, which logical addressing cannot do.
            if name.starts_with("llvm.memset.") {
                let [destination, fill, length, ..] = args else {
                    return Err(semantic("llvm.memset has unexpected operands"));
                };
                let destination_id = self.table.operand_id(*destination)?;
                let (into, destination) = match self.aliases.get(&destination_id) {
                    Some(alias) => (alias.pointee, alias.operand.clone()),
                    None => {
                        let (ty, value) = self.operand(*destination, None, record, fields)?;
                        match self.types[ty] {
                            DecodedType::Pointer { pointee, .. } => (pointee, value),
                            _ => {
                                return Err(semantic("llvm.memset destination is not a pointer"));
                            }
                        }
                    }
                };
                if self
                    .table
                    .integer(self.table.operand_id(*fill)?, self.types)?
                    != 0
                {
                    return Err(semantic("llvm.memset fills with a nonzero byte"));
                }
                let cleared = ir_type(into, self.types)?;
                let (size, _) = layout(&cleared)?;
                let bytes = self
                    .table
                    .integer(self.table.operand_id(*length)?, self.types)?;
                if bytes == u64::from(size) {
                    self.instructions.push(Instruction {
                        result: None,
                        kind: InstructionKind::Store {
                            pointer: destination,
                            value: zero_composite(&cleared)?,
                        },
                    });
                    return Ok(Lowered::Done);
                }
                // one store per element, because logical addressing cannot clear bytes
                // a widening bitcast narrows the recorded pointee, so ask the pointer itself
                let addressed = match &destination {
                    Operand::Value(id) => match &self.function.values[id.0 as usize] {
                        Type::Pointer { pointee, .. } => Some(pointee.as_ref().clone()),
                        _ => None,
                    },
                    _ => None,
                };
                let (element, stride, base, lead, first) = match (&cleared, &addressed) {
                    (Type::Array { element, .. }, _) => {
                        let (stride, _) = layout(element)?;
                        (element.as_ref().clone(), stride, destination.clone(), None, 0)
                    }
                    (_, Some(Type::Array { element, .. })) => {
                        let (stride, _) = layout(element)?;
                        (element.as_ref().clone(), stride, destination.clone(), None, 0)
                    }
                    // A pointer into an array clears a run of it, so the chain it was
                    // reached by is extended rather than started again.
                    _ => match self.element_chain(&destination) {
                        Some((base, lead, first)) => (cleared.clone(), size, base, lead, first),
                        None => {
                            return Err(semantic(format!(
                                "llvm.memset clears {bytes} bytes through a {size}-byte pointer into {addressed:?}"
                            )));
                        }
                    },
                };
                if stride == 0 || bytes % u64::from(stride) != 0 {
                    return Err(semantic(format!(
                        "llvm.memset clears {bytes} bytes, which is not whole {stride}-byte elements"
                    )));
                }
                let wanted = bytes / u64::from(stride);
                let space = match &base {
                    Operand::Value(id) => match &self.function.values[id.0 as usize] {
                        Type::Pointer { space, .. } => *space,
                        _ => return Err(semantic("llvm.memset destination is not a pointer")),
                    },
                    _ => return Err(semantic("llvm.memset destination is not addressable")),
                };
                let zero = zero_composite(&element)?;
                for index in first..first + wanted {
                    let step = Operand::Integer {
                        ty: Type::Int {
                            bits: 32,
                            signed: false,
                        },
                        value: index,
                    };
                    let kind = match &lead {
                        Some(lead) => {
                            let mut indices = lead.clone();
                            indices.push(step);
                            InstructionKind::BufferAddress {
                                pointer: base.clone(),
                                indices,
                            }
                        }
                        None => InstructionKind::ElementAddress {
                            pointer: base.clone(),
                            index: step,
                        },
                    };
                    let slot = emit(
                        &mut self.function,
                        &mut self.instructions,
                        Type::Pointer {
                            space,
                            pointee: Box::new(element.clone()),
                        },
                        kind,
                    );
                    self.instructions.push(Instruction {
                        result: None,
                        kind: InstructionKind::Store {
                            pointer: slot,
                            value: zero.clone(),
                        },
                    });
                }
                return Ok(Lowered::Done);
            }
            if args.len() != parameters.len() {
                return Err(semantic("LLVM call arity mismatch"));
            }
            let mut actual = Vec::new();
            for (&arg, &expected) in args.iter().zip(parameters) {
                let (ty, value) = self.operand(arg, None, record, fields)?;
                if ty != expected {
                    return Err(semantic("LLVM call argument type mismatch"));
                }
                actual.push(value);
            }
            // A lifetime marker bounds a local's live range for
            // LLVM's own optimizers. SPIR-V has no such thing, and
            // the variable is live for the whole function there.
            if name.starts_with("llvm.lifetime.") {
                return Ok(Lowered::Done);
            }
            let kind = if name.starts_with("air.normalize_function_constant_predicate.") {
                // A static initializer turns an integer expression derived
                // from function constants into the zero or one a gated
                // binding is tested against. Apple's CoreDisplay AIR passes
                // an unmasked i32 feature bitset here, while its i8 calls
                // include both Boolean loads and computed predicates: the
                // operation is `value != 0`, widened back to its input type.
                let [value] = actual.as_slice() else {
                    return Err(semantic(format!("LLVM intrinsic {name} takes one operand")));
                };
                let ty = ir_type(*result, self.types)?;
                normalize_function_constant_predicate(
                    value.clone(),
                    ty,
                    &mut self.function,
                    &mut self.instructions,
                )?
            } else {
                known_helper(&name, &actual).unwrap_or_else(|| air_intrinsic(&name, &actual))?
            };
            if matches!(self.types[*result], DecodedType::Void) {
                self.instructions.push(Instruction { result: None, kind });
                return Ok(Lowered::Done);
            }
            (*result, kind)
        };
        Ok(Lowered::Value(ty, kind))
    }

    /// The pointee type and address of one `llvm.memcpy` operand.
    ///
    /// A widening bitcast records the type its pointer really addresses; the
    /// copy is of that, not of what the cast claimed.
    fn copied_pointer(
        &mut self,
        encoded: u64,
        id: usize,
        record: &llvm_bitcode::bitcode::Record,
        fields: &[u64],
    ) -> Result<(usize, Operand), TranslateError> {
        if let Some(alias) = self.aliases.get(&id) {
            return Ok((alias.pointee, alias.operand.clone()));
        }
        let (ty, value) = self.operand(encoded, None, record, fields)?;
        match self.types[ty] {
            DecodedType::Pointer { pointee, .. } => Ok((pointee, value)),
            _ => Err(semantic("llvm.memcpy operand is not a pointer")),
        }
    }

    /// What `pointer` indexes and where, when it is one constant step into something.
    /// `Some(lead)` is a buffer chain, which keeps the indices before the last.
    fn element_chain(&self, pointer: &Operand) -> Option<(Operand, Option<Vec<Operand>>, u64)> {
        let Operand::Value(wanted) = pointer else {
            return None;
        };
        self.instructions.iter().rev().find_map(|instruction| {
            let result = instruction.result.as_ref()?;
            if result != wanted {
                return None;
            }
            match &instruction.kind {
                InstructionKind::ElementAddress {
                    pointer,
                    index: Operand::Integer { value, .. },
                } => Some((pointer.clone(), None, *value)),
                InstructionKind::BufferAddress { pointer, indices } => {
                    let (Operand::Integer { value, .. }, lead) = indices.split_last()? else {
                        return None;
                    };
                    Some((pointer.clone(), Some(lead.to_vec()), *value))
                }
                _ => None,
            }
        })
    }
}

/// Lower AIR's integer predicate normalization without treating it as a
/// numeric clamp. The comparison records the intrinsic's actual truth table;
/// the extension preserves Apple's i8 or i32 result representation.
fn normalize_function_constant_predicate(
    value: Operand,
    ty: Type,
    function: &mut Function,
    instructions: &mut Vec<Instruction>,
) -> Result<InstructionKind, TranslateError> {
    if !matches!(ty, Type::Int { .. }) {
        return Err(semantic(
            "AIR function-constant predicate normalization is not scalar integer",
        ));
    }
    let predicate = emit(
        function,
        instructions,
        Type::Bool,
        InstructionKind::IntegerCompare {
            predicate: IntegerPredicate::NotEqual,
            lhs: value,
            rhs: Operand::Integer {
                ty: ty.clone(),
                value: 0,
            },
        },
    );
    Ok(InstructionKind::Convert {
        op: ConvertOp::ZeroExtend,
        value: predicate,
    })
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::{Pass, PassPipeline};

    /// Recovery CoreDisplay AIR sends an i32 feature bitset straight to the
    /// intrinsic. Every nonzero bit pattern is true, not just literal one.
    #[test]
    fn a_function_constant_predicate_normalizes_every_nonzero_integer() {
        for (input, expected) in [(0, 0), (1, 1), (2, 1), (u32::MAX as u64, 1)] {
            let ty = Type::u32();
            let mut function = Function {
                name: "normalize".to_owned(),
                result: ty.clone(),
                parameters: Vec::new(),
                values: Vec::new(),
                blocks: Vec::new(),
            };
            let mut instructions = Vec::new();
            let kind = normalize_function_constant_predicate(
                Operand::Integer {
                    ty: ty.clone(),
                    value: input,
                },
                ty.clone(),
                &mut function,
                &mut instructions,
            )
            .expect("an integer predicate");
            let result = emit(&mut function, &mut instructions, ty.clone(), kind);
            function.blocks.push(Block {
                id: BlockId(0),
                name: "entry".to_owned(),
                instructions,
                terminator: Terminator::Return(Some(result)),
            });
            let mut module = Module {
                static_initializers: Vec::new(),
                globals: Vec::new(),
                functions: vec![function],
                entries: Vec::new(),
            };
            module.verify().expect("the lowered intrinsic is valid");
            PassPipeline::new([Pass::FoldConstants])
                .run(&mut module)
                .expect("the predicate folds");
            assert_eq!(
                module.functions[0].blocks[0].terminator,
                Terminator::Return(Some(Operand::Integer {
                    ty: ty.clone(),
                    value: expected,
                }))
            );
        }
    }
}
