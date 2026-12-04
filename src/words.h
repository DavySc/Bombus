/* The words the parser looks at, sorted by byte (bm_word's binary search).
   R: reserved in SQL Server (Microsoft's "Reserved Keywords (Transact-SQL)",
   its T-SQL table), so never an alias or a bare name. N: a keyword only where
   the grammar expects it. D: a statement word of Db2 or PostgreSQL, reserved
   there (never an alias), a plain name in T-SQL. X: a word of PostgreSQL only, N
   there, no word in T-SQL and Db2 (bm_known_in). Third column, PostgreSQL: P
   reserved there (PostgreSQL's reserved key words, also those that can be a
   function or type, PL/pgSQL's reserved words, and the statement words the
   parser reads as boundaries), _ a name there. Exception: PRECISION is on
   Microsoft's list but SQL Server takes it as a column name (a real schema has
   one), so it is N. */
#define WORDS \
	W(add, R, _) W(after, N, _) W(all, R, P) W(alter, R, P) W(analyse, X, P) W(analyze, X, P) W(and, R, P) \
	W(any, R, P) W(apply, N, _) W(array, X, P) W(as, R, P) W(asc, R, P) W(asymmetric, X, P) W(at, N, _) \
	W(authorization, R, P) W(backup, R, _) W(before, N, _) W(begin, R, P) W(between, R, _) W(both, X, P) \
	W(break, R, _) W(browse, R, _) W(bulk, R, _) W(by, R, P) W(call, D, P) W(cascade, R, _) W(case, R, P) \
	W(cast, N, P) W(catch, N, _) W(check, R, P) W(checkpoint, R, _) W(close, R, _) W(clustered, R, _) \
	W(coalesce, R, _) W(collate, R, P) W(collation, X, P) W(column, R, P) W(commit, R, P) W(compute, R, _) \
	W(concurrently, X, P) W(constraint, R, P) W(contains, R, _) W(containstable, R, _) W(continue, R, _) \
	W(convert, R, _) W(create, R, P) W(cross, R, P) W(current, R, _) W(current_catalog, X, P) \
	W(current_date, R, P) W(current_role, X, P) W(current_schema, X, P) W(current_time, R, P) \
	W(current_timestamp, R, P) W(current_user, R, P) W(cursor, R, _) W(database, R, _) W(dbcc, R, _) \
	W(deallocate, R, _) W(declare, R, P) W(default, R, P) W(deferrable, X, P) W(delete, R, P) \
	W(deny, R, _) W(desc, R, P) W(disable, N, _) W(disk, R, _) W(distinct, R, P) W(distributed, R, _) \
	W(do, D, P) W(double, R, _) W(drop, R, P) W(dump, R, _) W(else, R, P) W(elseif, D, _) W(elsif, X, _) W(enable, N, _) \
	W(end, R, P) W(errlvl, R, _) W(escape, R, _) W(except, R, P) W(exception, X, _) W(exec, R, _) W(execute, R, P) \
	W(exists, R, _) W(exit, R, _) W(external, R, _) W(false, X, P) W(fetch, R, P) W(file, R, _) \
	W(fillfactor, R, _) W(for, R, P) W(foreach, X, P) W(foreign, R, P) W(freetext, R, _) \
	W(freetexttable, R, _) W(freeze, X, P) W(from, R, P) W(full, R, P) W(function, R, _) W(goto, R, _) \
	W(grant, R, P) W(group, R, P) W(handler, D, _) W(having, R, P) W(holdlock, R, _) W(identity, R, _) \
	W(identity_insert, R, _) W(identitycol, R, _) W(if, R, P) W(ilike, X, P) W(in, R, P) W(index, R, _) \
	W(initially, X, P) W(inner, R, P) W(insert, R, P) W(instead, N, _) W(intersect, R, P) W(into, R, P) \
	W(is, R, P) W(iterate, D, _) W(join, R, P) W(key, R, _) W(kill, R, _) W(lateral, X, P) \
	W(leading, X, P) W(leave, D, _) W(left, R, P) W(like, R, P) W(limit, X, P) W(lineno, R, _) \
	W(load, R, _) W(localtime, X, P) W(localtimestamp, X, P) W(loop, D, P) W(matched, N, _) W(merge, R, P) \
	W(national, R, _) W(natural, X, P) W(next, N, _) W(nocheck, R, _) W(nonclustered, R, _) W(not, R, P) \
	W(null, R, P) W(nullif, R, _) W(of, R, _) W(off, R, _) W(offset, N, P) W(offsets, R, _) W(on, R, P) \
	W(only, X, P) W(open, R, _) W(opendatasource, R, _) W(openquery, R, _) W(openrowset, R, _) \
	W(openxml, R, _) W(option, R, _) W(or, R, P) W(order, R, P) W(out, N, _) W(outer, R, P) \
	W(output, N, _) W(over, R, _) W(overlaps, X, P) W(partition, N, _) W(percent, R, _) W(pivot, R, _) \
	W(placing, X, P) W(plan, R, _) W(precision, N, _) W(primary, R, P) W(print, R, _) W(proc, R, _) \
	W(procedure, R, _) W(public, R, _) W(raiserror, R, _) W(read, R, _) W(readtext, R, _) \
	W(reconfigure, R, _) W(references, R, P) W(repeat, D, _) W(replication, R, _) W(resignal, D, _) \
	W(restore, R, _) W(restrict, R, _) W(return, R, P) W(returning, X, P) W(returns, N, _) W(revert, R, _) \
	W(revoke, R, _) W(right, R, P) W(rollback, R, P) W(rowcount, R, _) W(rowguidcol, R, _) W(rule, R, _) \
	W(save, R, _) W(schema, R, _) W(securityaudit, R, _) W(select, R, P) W(semantickeyphrasetable, R, _) \
	W(semanticsimilaritydetailstable, R, _) W(semanticsimilaritytable, R, _) W(session_user, R, P) \
	W(set, R, P) W(setuser, R, _) W(shutdown, R, _) W(signal, D, _) W(similar, X, P) W(some, R, P) \
	W(source, N, _) W(statistics, R, _) W(strict, X, P) W(symmetric, X, P) W(system_user, R, P) \
	W(table, R, P) W(tablesample, R, P) W(target, N, _) W(textsize, R, _) W(then, R, P) W(throw, N, _) \
	W(ties, N, _) W(to, R, P) W(top, R, _) W(trailing, X, P) W(tran, R, _) W(transaction, R, _) \
	W(trigger, R, _) W(true, X, P) W(truncate, R, P) W(try, N, _) W(try_cast, N, _) W(try_convert, R, _) \
	W(tsequal, R, _) W(union, R, P) W(unique, R, P) W(unpivot, R, _) W(until, D, _) W(update, R, P) \
	W(updatetext, R, _) W(use, R, _) W(user, R, P) W(using, N, P) W(values, R, P) W(variadic, X, P) \
	W(varying, R, _) W(verbose, X, P) W(view, R, _) W(waitfor, R, _) W(when, R, P) W(where, R, P) \
	W(while, R, P) W(window, X, P) W(with, R, P) W(within, N, _) W(writetext, R, _)
#define W(w, r, p) K_##w,
enum { K_NONE, WORDS K_COUNT };
#undef W
