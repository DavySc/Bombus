/* The words the parser looks at, sorted by byte (bm_word's binary search).
   R: reserved in SQL Server (Microsoft's "Reserved Keywords (Transact-SQL)",
   its T-SQL table), so never an alias or a bare name. N: a keyword only where
   the grammar expects it. D: a statement word of Db2 or PostgreSQL, reserved
   there (never an alias), a plain name in T-SQL. Exception: PRECISION is on
   Microsoft's list but SQL Server takes it as a column name (a real schema has
   one), so it is N. */
#define WORDS \
	W(add, R) W(after, N) W(all, R) W(alter, R) W(and, R) W(any, R) W(apply, N) W(as, R) W(asc, R) \
	W(at, N) W(authorization, R) W(backup, R) W(before, N) W(begin, R) W(between, R) W(break, R) \
	W(browse, R) W(bulk, R) W(by, R) W(call, D) W(cascade, R) W(case, R) W(cast, N) W(catch, N) W(check, R) \
	W(checkpoint, R) W(close, R) W(clustered, R) W(coalesce, R) W(collate, R) W(column, R) W(commit, R) \
	W(compute, R) W(constraint, R) W(contains, R) W(containstable, R) W(continue, R) W(convert, R) \
	W(create, R) W(cross, R) W(current, R) W(current_date, R) W(current_time, R) W(current_timestamp, R) \
	W(current_user, R) W(cursor, R) W(database, R) W(dbcc, R) W(deallocate, R) W(declare, R) \
	W(default, R) W(delete, R) W(deny, R) W(desc, R) W(disable, N) W(disk, R) W(distinct, R) \
	W(distributed, R) W(do, D) W(double, R) W(drop, R) W(dump, R) W(else, R) W(elseif, D) W(enable, N) W(end, R) \
	W(errlvl, R) W(escape, R) W(except, R) W(exec, R) W(execute, R) W(exists, R) W(exit, R) \
	W(external, R) W(fetch, R) W(file, R) W(fillfactor, R) W(for, R) W(foreign, R) W(freetext, R) \
	W(freetexttable, R) W(from, R) W(full, R) W(function, R) W(goto, R) W(grant, R) W(group, R) W(handler, D) \
	W(having, R) W(holdlock, R) W(identity, R) W(identity_insert, R) W(identitycol, R) W(if, R) \
	W(in, R) W(index, R) W(inner, R) W(insert, R) W(instead, N) W(intersect, R) W(into, R) W(is, R) W(iterate, D) \
	W(join, R) W(key, R) W(kill, R) W(leave, D) W(left, R) W(like, R) W(lineno, R) W(load, R) W(loop, D) W(matched, N) \
	W(merge, R) W(national, R) W(next, N) W(nocheck, R) W(nonclustered, R) W(not, R) W(null, R) \
	W(nullif, R) W(of, R) W(off, R) W(offset, N) W(offsets, R) W(on, R) W(open, R) \
	W(opendatasource, R) W(openquery, R) W(openrowset, R) W(openxml, R) W(option, R) W(or, R) \
	W(order, R) W(out, N) W(outer, R) W(output, N) W(over, R) W(partition, N) W(percent, R) \
	W(pivot, R) W(plan, R) W(precision, N) W(primary, R) W(print, R) W(proc, R) W(procedure, R) \
	W(public, R) W(raiserror, R) W(read, R) W(readtext, R) W(reconfigure, R) W(references, R) W(repeat, D) \
	W(replication, R) W(resignal, D) W(restore, R) W(restrict, R) W(return, R) W(returns, N) W(revert, R) \
	W(revoke, R) W(right, R) W(rollback, R) W(rowcount, R) W(rowguidcol, R) W(rule, R) W(save, R) \
	W(schema, R) W(securityaudit, R) W(select, R) W(semantickeyphrasetable, R) \
	W(semanticsimilaritydetailstable, R) W(semanticsimilaritytable, R) W(session_user, R) W(set, R) \
	W(setuser, R) W(shutdown, R) W(signal, D) W(some, R) W(source, N) W(statistics, R) W(system_user, R) \
	W(table, R) W(tablesample, R) W(target, N) W(textsize, R) W(then, R) W(throw, N) W(ties, N) \
	W(to, R) W(top, R) W(tran, R) W(transaction, R) W(trigger, R) W(truncate, R) W(try, N) \
	W(try_cast, N) W(try_convert, R) W(tsequal, R) W(union, R) W(unique, R) W(unpivot, R) W(until, D) \
	W(update, R) W(updatetext, R) W(use, R) W(user, R) W(using, N) W(values, R) W(varying, R) \
	W(view, R) W(waitfor, R) W(when, R) W(where, R) W(while, R) W(with, R) W(within, N) \
	W(writetext, R)
#define W(w, r) K_##w,
enum { K_NONE, WORDS K_COUNT };
#undef W
