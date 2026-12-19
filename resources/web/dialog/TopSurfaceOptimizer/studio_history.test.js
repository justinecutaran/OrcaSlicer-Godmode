'use strict';

const assert = require('assert');
const SH = require('./studio_history.js');

let passed = 0;
function test(name, fn) {
    fn();
    passed++;
    console.log(`  PASS: ${name}`);
}

console.log('Running studio_history.test.js...');

test('History stack undo/redo preserves deep-cloned snapshots and clears redo on new edit', () => {
    const h = SH.createHistory(3);
    let cur = { samples: [{ id: 1, batch: 1, score: null }] };

    h.push('Score #1', cur);
    cur = { samples: [{ id: 1, batch: 1, score: 8.5 }] };

    h.push('Add Batch 2', cur);
    cur = { samples: [{ id: 1, batch: 1, score: 8.5 }, { id: 2, batch: 2, score: null }] };

    assert.strictEqual(h.canUndo(), true);
    assert.strictEqual(h.canRedo(), false);
    assert.strictEqual(h.peekUndoLabel(), 'Add Batch 2');

    // Undo Add Batch 2
    const u1 = h.undo(cur);
    assert.strictEqual(u1.label, 'Add Batch 2');
    cur = u1.payload;
    assert.strictEqual(cur.samples.length, 1);
    assert.strictEqual(h.canRedo(), true);
    assert.strictEqual(h.peekRedoLabel(), 'Add Batch 2');

    // Undo Score #1
    const u2 = h.undo(cur);
    assert.strictEqual(u2.label, 'Score #1');
    cur = u2.payload;
    assert.strictEqual(cur.samples[0].score, null);
    assert.strictEqual(h.canUndo(), false);

    // Redo Score #1
    const r1 = h.redo(cur);
    assert.strictEqual(r1.label, 'Score #1');
    cur = r1.payload;
    assert.strictEqual(cur.samples[0].score, 8.5);
    assert.strictEqual(h.canRedo(), true);

    // New edit clears redo stack
    h.push('Edit Score #1', cur);
    cur = { samples: [{ id: 1, batch: 1, score: 9.0 }] };
    assert.strictEqual(h.canRedo(), false);

    // Respects maxDepth = 3
    h.push('Edit 2', cur);
    h.push('Edit 3', cur);
    h.push('Edit 4', cur);
    assert.strictEqual(h.undoCount(), 3);
});

test('History entry meta (e.g. deletedValueSet) persists symmetrically across undo and redo', () => {
    const h = SH.createHistory(10);
    const deletedSet = { id: 'vs_42', name: 'PET-CF Seams', samples: [{ id: 1, score: 8.5 }] };
    let cur = { loadedSetId: 'vs_42' };

    h.push('Delete Set "PET-CF Seams"', cur, { deletedValueSet: deletedSet });
    cur = { loadedSetId: null };

    const u = h.undo(cur);
    assert.strictEqual(u.payload.loadedSetId, 'vs_42');
    assert.strictEqual(u.meta.deletedValueSet.id, 'vs_42');
    cur = u.payload;

    const r = h.redo(cur);
    assert.strictEqual(r.payload.loadedSetId, null);
    assert.strictEqual(r.meta.deletedValueSet.id, 'vs_42');
    cur = r.payload;

    const u2 = h.undo(cur);
    assert.strictEqual(u2.payload.loadedSetId, 'vs_42');
    assert.strictEqual(u2.meta.deletedValueSet.name, 'PET-CF Seams');
});

test('removeBatch, removeSampleById, and summarizeBatches operate immutably', () => {
    const samples = [
        { id: 1, batch: 1, source: 'BB', score: 6.5 },
        { id: 2, batch: 1, source: 'BB', score: 8.5 },
        { id: 3, batch: 2, source: 'BO', score: null },
        { id: 4, batch: 2, source: 'BO', score: 7.0 }
    ];

    const summary = SH.summarizeBatches(samples, false);
    assert.deepStrictEqual(summary, [
        { batch: 1, count: 2, scoredCount: 2, source: 'BB' },
        { batch: 2, count: 2, scoredCount: 1, source: 'BO' }
    ]);

    const afterBatchDel = SH.removeBatch(samples, 2);
    assert.strictEqual(afterBatchDel.length, 2);
    assert.strictEqual(samples.length, 4); // immutable

    const afterRowDel = SH.removeSampleById(samples, 3);
    assert.deepStrictEqual(afterRowDel.map(s => s.id), [1, 2, 4]);

    // Contextual summary counts spanScores
    const ctxSummary = SH.summarizeBatches([
        { id: 1, batch: 1, source: 'DoE', spanScores: { '5': 9, '15': 8 } },
        { id: 2, batch: 1, source: 'DoE', spanScores: {} }
    ], true);
    assert.deepStrictEqual(ctxSummary, [
        { batch: 1, count: 2, scoredCount: 1, source: 'DoE' }
    ]);
});

console.log(`All ${passed} studio history tests passed!`);
